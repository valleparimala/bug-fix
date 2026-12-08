package repository

// Integration test against a real Postgres (the migrations are applied by the caller):
//
//	TEST_DATABASE_URL=postgres://user:pass@localhost:5432/sentinel_test go test ./internal/db/repository/
//
// It is skipped when TEST_DATABASE_URL is not set, and refuses a database whose URL does not contain
// "_test": one test soft-deletes every camera.

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
	"github.com/jackc/pgx/v5/pgxpool"
)

func testPool(t *testing.T) *pgxpool.Pool {
	t.Helper()
	url := os.Getenv("TEST_DATABASE_URL")
	if url == "" {
		t.Skip("TEST_DATABASE_URL not set")
	}
	if !strings.Contains(url, "_test") {
		t.Skip("TEST_DATABASE_URL must point at a throwaway database whose name contains _test")
	}
	pool, err := pgxpool.New(context.Background(), url)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(pool.Close)
	// The archiver adds the gate columns at start-up; the test database gets them the same way.
	if err := NewEventRepo(pool).EnsureGateColumns(context.Background()); err != nil {
		t.Fatal(err)
	}
	return pool
}

func newGateCamera(t *testing.T, ctx context.Context, repo *CameraRepo, name, role string) uuid.UUID {
	t.Helper()
	cam := models.Camera{Name: name, RTSPURL: "rtsp://x/" + name, Status: "active", FPSTarget: 5, GateRole: role}
	if err := repo.Create(ctx, &cam); err != nil {
		t.Fatal(err)
	}
	return cam.ID
}

func TestGatePlateSessions(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	cams, events := NewCameraRepo(pool), NewEventRepo(pool)
	if _, err := events.EnsureOneOpenVisit(ctx); err != nil { // the archiver does this at start-up
		t.Fatal(err)
	}
	entry := newGateCamera(t, ctx, cams, "it-entry-"+uuid.NewString()[:8], "entry")
	exit := newGateCamera(t, ctx, cams, "it-exit-"+uuid.NewString()[:8], "exit")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id = $1 OR exit_camera_id = $2`, entry, exit)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id IN ($1, $2)`, entry, exit)
	})
	now := time.Now()
	read := func(cam uuid.UUID, plate string, at time.Time) (uuid.UUID, string) {
		t.Helper()
		id, role, err := events.ProcessLicensePlate(ctx, plate, "truck", cam, at, at, nil, nil, uuid.Nil)
		if err != nil {
			t.Fatalf("ProcessLicensePlate(%q, uuid.Nil): %v", plate, err)
		}
		return id, role
	}

	a, _ := read(entry, "AP39TA1234", now)
	b, _ := read(entry, "AP39TA1235", now.Add(time.Second)) // sequential fleet truck: a different vehicle
	c, _ := read(entry, "AP39TA1243", now.Add(2*time.Second))
	if a == uuid.Nil || b == uuid.Nil || c == uuid.Nil {
		t.Fatalf("entry reads must open sessions: %v %v %v", a, b, c)
	}
	if a == b || a == c || b == c {
		t.Fatalf("sequential plates were merged: %v %v %v", a, b, c)
	}

	if again, _ := read(entry, "AP39TA1234", now.Add(3*time.Second)); again != a {
		t.Errorf("the same plate must hit its own session: %v != %v", again, a)
	}
	if lookAlike, _ := read(entry, "AP39TAI234", now.Add(4*time.Second)); lookAlike != a {
		t.Errorf("an OCR look-alike (I for 1) must hit the same session: %v != %v", lookAlike, a)
	}

	for _, garbage := range []string{"P2439", "1234", "HELLO", "XX11AA1234"} {
		if id, role := read(entry, garbage, now.Add(5*time.Second)); id != uuid.Nil || role != "ignored" {
			t.Errorf("garbage plate %q opened a session: %v %q", garbage, id, role)
		}
	}

	// The exit of 1235 closes truck b, not its neighbours.
	if closed, _ := read(exit, "AP39TA1235", now.Add(time.Minute)); closed != b {
		t.Errorf("exit of AP39TA1235 closed %v, want %v", closed, b)
	}
	var status string
	if err := pool.QueryRow(ctx, `SELECT session_status FROM vehicle_sessions WHERE id = $1`, a).Scan(&status); err != nil || status != "OPEN" {
		t.Errorf("neighbour truck a must stay OPEN, got %q (%v)", status, err)
	}

	// An exit with no matching entry is logged as an orphan exit.
	orphan, _ := read(exit, "MH12AB9999", now.Add(2*time.Minute))
	if err := pool.QueryRow(ctx, `SELECT session_status FROM vehicle_sessions WHERE id = $1`, orphan).Scan(&status); err != nil || status != "ORPHAN_EXIT" {
		t.Errorf("unmatched exit: status %q (%v)", status, err)
	}
}

func TestCameraListIsAnEmptyArrayNotNull(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	repo := NewCameraRepo(pool)
	if _, err := pool.Exec(ctx, `UPDATE cameras SET deleted_at = now() WHERE deleted_at IS NULL`); err != nil {
		t.Fatal(err)
	}
	cams, err := repo.List(ctx)
	if err != nil {
		t.Fatal(err)
	}
	body, _ := json.Marshal(map[string]any{"items": cams, "total": len(cams)})
	if !strings.Contains(string(body), `"items":[]`) {
		t.Fatalf("an empty list must encode as [], got %s", body)
	}
}

func TestClearAIStreams(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	repo := NewCameraRepo(pool)
	cam := models.Camera{Name: "it-ai-" + uuid.NewString()[:8], RTSPURL: "rtsp://x/main", AIRTSPURL: "rtsp://x/sub", Status: "active", FPSTarget: 5}
	if err := repo.Create(ctx, &cam); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id = $1`, cam.ID) })

	n, err := repo.ClearAIStreams(ctx)
	if err != nil || n < 1 {
		t.Fatalf("ClearAIStreams = %d, %v", n, err)
	}
	got, err := repo.Get(ctx, cam.ID)
	if err != nil || got.AIRTSPURL != "" || got.RTSPURL != "rtsp://x/main" {
		t.Fatalf("after clearing: %+v (%v)", got, err)
	}
	if n, _ := repo.ClearAIStreams(ctx); n != 0 {
		t.Errorf("second run must change nothing, changed %d", n)
	}
}

// Bucket item: a vehicle must never be "Inside" twice. Whatever entry camera reads it and however long
// after its entry, a plate with an open visit (OPEN or PROLONGED, look-alikes folded) joins that visit;
// only an exit camera ends it, and only then can a new visit start.
func TestOneOpenVisitPerPlate(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	cams, events := NewCameraRepo(pool), NewEventRepo(pool)
	if _, err := events.EnsureOneOpenVisit(ctx); err != nil {
		t.Fatal(err)
	}
	lane1 := newGateCamera(t, ctx, cams, "it-lane1-"+uuid.NewString()[:8], "entry")
	lane2 := newGateCamera(t, ctx, cams, "it-lane2-"+uuid.NewString()[:8], "entry")
	exit := newGateCamera(t, ctx, cams, "it-out-"+uuid.NewString()[:8], "exit")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id IN ($1, $2) OR exit_camera_id = $3`, lane1, lane2, exit)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id IN ($1, $2, $3)`, lane1, lane2, exit)
	})
	// presence: when the vehicle's current presence at the camera began.
	readDuring := func(cam uuid.UUID, plate string, at, presence time.Time) uuid.UUID {
		t.Helper()
		id, _, err := events.ProcessLicensePlate(ctx, plate, "car", cam, at, presence, nil, nil, uuid.Nil)
		if err != nil {
			t.Fatalf("ProcessLicensePlate(%q, uuid.Nil): %v", plate, err)
		}
		return id
	}
	read := func(cam uuid.UUID, plate string, at time.Time) uuid.UUID {
		t.Helper()
		return readDuring(cam, plate, at, at)
	}
	openVisits := func(plate string) int {
		t.Helper()
		var n int
		if err := pool.QueryRow(ctx, withCanon(`SELECT count(*) FROM vehicle_sessions WHERE `+openVisit+` AND {canon} = $1`), plate).Scan(&n); err != nil {
			t.Fatal(err)
		}
		return n
	}

	plate := "KA05MN" + fmt.Sprintf("%04d", time.Now().Nanosecond()%9000+1000)
	start := time.Now()
	first := read(lane1, plate, start)
	if got := read(lane2, plate, start.Add(5*time.Second)); got != first {
		t.Errorf("a second entry lane opened another visit: %v != %v", got, first)
	}
	if got := read(lane1, plate, start.Add(3*time.Hour)); got != first {
		t.Errorf("a read hours later opened another visit: %v != %v", got, first)
	}
	if n := openVisits(plate); n != 1 {
		t.Fatalf("%d open visits for %s, want 1", n, plate)
	}

	// The visit becomes PROLONGED (no exit for a day). A truck that has been standing at the entry camera
	// all along (its presence began before the visit was last refreshed) is still the same visit.
	if _, err := pool.Exec(ctx, `UPDATE vehicle_sessions SET session_status = 'PROLONGED', updated_at = NOW() WHERE id = $1`, first); err != nil {
		t.Fatal(err)
	}
	now := time.Now()
	if got := readDuring(lane1, plate, now, now.Add(-30*time.Hour)); got != first {
		t.Errorf("a vehicle standing at the entry camera since before its visit was refreshed got a new visit")
	}

	// Bug report: Monday's truck never exited (PROLONGED), and comes back on Wednesday. Wednesday's trip
	// must be recorded as a new visit; Monday's stays PROLONGED for the exit camera or the operator.
	if _, err := pool.Exec(ctx, `UPDATE vehicle_sessions SET updated_at = NOW() - INTERVAL '30 hours' WHERE id = $1`, first); err != nil {
		t.Fatal(err)
	}
	wednesday := readDuring(lane2, plate, now, now)
	if wednesday == uuid.Nil || wednesday == first {
		t.Fatalf("the returning truck must open a new visit, got %v (Monday's is %v)", wednesday, first)
	}
	var mondayStatus string
	if err := pool.QueryRow(ctx, `SELECT session_status FROM vehicle_sessions WHERE id = $1`, first).Scan(&mondayStatus); err != nil || mondayStatus != "PROLONGED" {
		t.Errorf("Monday's visit is %q (%v), want it left PROLONGED (no exit invented)", mondayStatus, err)
	}
	if again := readDuring(lane1, plate, now.Add(time.Minute), now); again != wednesday {
		t.Errorf("a second read on Wednesday opened a third visit: %v", again)
	}

	// The exit closes the newest visit (Wednesday's); Monday's stays for review.
	if got := read(exit, plate, now.Add(time.Hour)); got != wednesday {
		t.Fatalf("exit closed %v, want Wednesday's visit %v", got, wednesday)
	}
	second := read(lane1, plate, now.Add(2*time.Hour))
	if second == uuid.Nil || second == first || second == wednesday {
		t.Fatalf("an entry after the exit must open a new visit, got %v", second)
	}

	// Two reads of a new plate at the same moment (two archivers, a burst): one visit.
	racer := "KA05MN" + fmt.Sprintf("%04d", (time.Now().Nanosecond()+4321)%9000+1000)
	var wg sync.WaitGroup
	ids := make([]uuid.UUID, 8)
	for i := range ids {
		wg.Add(1)
		go func(i int) {
			defer wg.Done()
			id, _, err := events.ProcessLicensePlate(ctx, racer, "car", lane1, time.Now(), time.Now(), nil, nil, uuid.Nil)
			if err != nil {
				t.Errorf("concurrent read: %v", err)
			}
			ids[i] = id
		}(i)
	}
	wg.Wait()
	for _, id := range ids[1:] {
		if id != ids[0] {
			t.Errorf("concurrent entry reads returned different visits: %v", ids)
			break
		}
	}
	if n := openVisits(racer); n != 1 {
		t.Errorf("%d open visits after concurrent reads, want 1", n)
	}
}

// Databases written by builds without the rule can already hold several open visits of one plate. Start-up
// keeps the earliest (the real entry), marks the later copies DUPLICATE without inventing an exit, and the
// vehicle-session list no longer shows them.
func TestEnsureOneOpenVisitCleansUpExistingDuplicates(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	cams, events := NewCameraRepo(pool), NewEventRepo(pool)
	entry := newGateCamera(t, ctx, cams, "it-dup-"+uuid.NewString()[:8], "entry")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id = $1`, entry)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id = $1`, entry)
	})
	if _, err := pool.Exec(ctx, `DROP INDEX IF EXISTS uq_vehicle_sessions_one_open_entry`); err != nil {
		t.Fatal(err)
	}
	plate := "TN09ZX" + fmt.Sprintf("%04d", time.Now().Nanosecond()%9000+1000)
	earliest := time.Now().Add(-2 * time.Hour)
	var keep, copy1, copy2 uuid.UUID
	for _, row := range []struct {
		id *uuid.UUID
		at time.Time
	}{{&copy1, earliest.Add(time.Hour)}, {&keep, earliest}, {&copy2, earliest.Add(90 * time.Minute)}} {
		if err := pool.QueryRow(ctx, `
			INSERT INTO vehicle_sessions (vehicle_type, plate_number, authorization_status, entry_camera_id, entry_time, session_status)
			VALUES ('car', $1, 'authorized', $2, $3, 'OPEN') RETURNING id`, plate, entry, row.at).Scan(row.id); err != nil {
			t.Fatal(err)
		}
	}

	marked, err := events.EnsureOneOpenVisit(ctx)
	if err != nil {
		t.Fatal(err)
	}
	if marked < 2 {
		t.Errorf("marked %d duplicates, want at least 2", marked)
	}
	status := func(id uuid.UUID) string {
		var s string
		var exit *time.Time
		if err := pool.QueryRow(ctx, `SELECT session_status, exit_time FROM vehicle_sessions WHERE id = $1`, id).Scan(&s, &exit); err != nil {
			t.Fatal(err)
		}
		if exit != nil {
			t.Errorf("visit %v got an exit time it never had", id)
		}
		return s
	}
	if s := status(keep); s != "OPEN" {
		t.Errorf("the earliest visit is %q, want OPEN", s)
	}
	for _, id := range []uuid.UUID{copy1, copy2} {
		if s := status(id); s != "DUPLICATE" {
			t.Errorf("copy %v is %q, want DUPLICATE", id, s)
		}
	}
	listed, err := events.ListVehicleSessions(ctx, VehicleSessionFilter{})
	if err != nil {
		t.Fatal(err)
	}
	for _, s := range listed {
		if s.ID == copy1 || s.ID == copy2 {
			t.Errorf("a DUPLICATE copy is still listed: %v", s.ID)
		}
	}
	if again, err := events.EnsureOneOpenVisit(ctx); err != nil || again != 0 {
		t.Errorf("a second start changed %d rows (%v); it must change nothing", again, err)
	}
}

// The wallboard asks for "today's visits", "who is inside" and "this plate"; each filter must
// work on its own and the list must stay bounded.
func TestListVehicleSessionsFilter(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	tag := "IT" + strings.ToUpper(uuid.NewString()[:6])
	t.Cleanup(func() { _, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE plate_number LIKE $1`, tag+"%") })

	now := time.Now()
	insert := func(plate, status string, entry, exit *time.Time) {
		t.Helper()
		if _, err := pool.Exec(ctx, `INSERT INTO vehicle_sessions (plate_number, authorization_status, session_status, entry_time, exit_time)
			VALUES ($1, 'unknown', $2, $3, $4)`, plate, status, entry, exit); err != nil {
			t.Fatal(err)
		}
	}
	yesterday, today := now.Add(-26*time.Hour), now.Add(-1*time.Hour)
	insert(tag+"OLD1", "CLOSED", &yesterday, &yesterday) // finished yesterday
	insert(tag+"SPAN2", "CLOSED", &yesterday, &today)    // entered yesterday, left today
	insert(tag+"OPEN3", "OPEN", &today, nil)             // inside now
	insert(tag+"ORPH4", "ORPHAN_EXIT", nil, &today)      // exit without entry, today
	insert(tag+"DUP5", "DUPLICATE", &today, nil)         // never listed

	events := NewEventRepo(pool)
	plates := func(f VehicleSessionFilter) map[string]bool {
		t.Helper()
		f.Plate = strPtr(tag) // keep other tests' rows out
		rows, err := events.ListVehicleSessions(ctx, f)
		if err != nil {
			t.Fatal(err)
		}
		got := map[string]bool{}
		for _, s := range rows {
			got[strings.TrimPrefix(s.LicensePlate, tag)] = true
		}
		return got
	}
	want := func(name string, got map[string]bool, exp ...string) {
		t.Helper()
		if len(got) != len(exp) {
			t.Errorf("%s: got %v, want %v", name, got, exp)
			return
		}
		for _, p := range exp {
			if !got[p] {
				t.Errorf("%s: missing %s in %v", name, p, got)
			}
		}
	}

	want("no filter", plates(VehicleSessionFilter{}), "OLD1", "SPAN2", "OPEN3", "ORPH4")
	midnight := now.Add(-12 * time.Hour)
	want("since", plates(VehicleSessionFilter{Since: &midnight}), "SPAN2", "OPEN3", "ORPH4")
	want("status OPEN", plates(VehicleSessionFilter{Status: strPtr("OPEN")}), "OPEN3")
	want("limit", plates(VehicleSessionFilter{Limit: 2}), "ORPH4", "OPEN3") // newest two by created_at

	// plate search ignores case and spaces
	f := VehicleSessionFilter{Plate: strPtr(strings.ToLower(tag[:2]) + " " + tag[2:] + " open")}
	rows, err := events.ListVehicleSessions(ctx, f)
	if err != nil {
		t.Fatal(err)
	}
	if len(rows) != 1 || rows[0].LicensePlate != tag+"OPEN3" {
		t.Errorf("plate search: got %d rows (%v), want only %sOPEN3", len(rows), rows, tag)
	}
}

func strPtr(s string) *string { return &s }

// The box stored with a visit must be the one of the snapshot the visit keeps: the first entry
// frame's box stays when later frames arrive, and the exit box lands on the exit side.
func TestSnapshotBoxFollowsTheKeptImage(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	cams, events := NewCameraRepo(pool), NewEventRepo(pool)
	if err := events.EnsureGateColumns(ctx); err != nil {
		t.Fatal(err)
	}
	if _, err := events.EnsureOneOpenVisit(ctx); err != nil {
		t.Fatal(err)
	}
	entry := newGateCamera(t, ctx, cams, "it-box-in-"+uuid.NewString()[:8], "entry")
	exit := newGateCamera(t, ctx, cams, "it-box-out-"+uuid.NewString()[:8], "exit")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id = $1 OR exit_camera_id = $2`, entry, exit)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id IN ($1, $2)`, entry, exit)
	})
	plate := "KA07BX1234" // a valid Indian plate; the cleanup above removes the visit by camera
	img, first, later := strPtr("/media/snapshots/box-test.jpg"), &models.BBox{X: 10, Y: 20, W: 30, H: 40}, &models.BBox{X: 50, Y: 50, W: 45, H: 45}
	now := time.Now()
	id, _, err := events.ProcessLicensePlate(ctx, plate, "truck", entry, now, now, img, first, uuid.Nil)
	if err != nil || id == uuid.Nil {
		t.Fatalf("entry: id=%v err=%v", id, err)
	}
	if _, _, err := events.ProcessLicensePlate(ctx, plate, "truck", entry, now.Add(2*time.Second), now, img, later, uuid.Nil); err != nil {
		t.Fatal(err)
	}
	exitImg, exitBox := strPtr("/media/snapshots/box-test-out.jpg"), &models.BBox{X: 1, Y: 2, W: 3, H: 4}
	if _, _, err := events.ProcessLicensePlate(ctx, plate, "truck", exit, now.Add(time.Minute), now.Add(time.Minute), exitImg, exitBox, uuid.Nil); err != nil {
		t.Fatal(err)
	}
	rows, err := events.ListVehicleSessions(ctx, VehicleSessionFilter{Plate: &plate})
	if err != nil || len(rows) != 1 {
		t.Fatalf("list: %d rows, err=%v", len(rows), err)
	}
	got := rows[0]
	if got.EntryBox == nil || *got.EntryBox != *first {
		t.Errorf("entry box = %+v, want the first frame's %+v", got.EntryBox, first)
	}
	if got.ExitBox == nil || *got.ExitBox != *exitBox {
		t.Errorf("exit box = %+v, want %+v", got.ExitBox, exitBox)
	}
}

// Review queue: an unread track is listed, identifying it runs the gate ledger (a visit opens, read
// by the operator) and takes it out of the queue; fragments and dismissed tracks are never listed.
func TestReviewQueueIdentifyAndDismiss(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	cams, events := NewCameraRepo(pool), NewEventRepo(pool)
	if err := events.EnsureGateColumns(ctx); err != nil {
		t.Fatal(err)
	}
	if _, err := events.EnsureOneOpenVisit(ctx); err != nil {
		t.Fatal(err)
	}
	cam := newGateCamera(t, ctx, cams, "it-review-"+uuid.NewString()[:8], "entry")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id = $1`, cam)
		_, _ = pool.Exec(ctx, `DELETE FROM event_sessions WHERE camera_id = $1`, cam)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id = $1`, cam)
	})
	img := "/media/snapshots/review-test.jpg"
	track := func(frames int, meta string) uuid.UUID {
		t.Helper()
		s := models.EventSession{SessionID: uuid.New(), CameraID: cam, ClassName: "truck", Severity: models.SeverityCritical,
			Status: "closed", StartedAt: time.Now().Add(-time.Minute), PeakConfidence: 0.9, FrameCount: frames,
			ThumbnailKey: &img, Metadata: json.RawMessage(meta)}
		if err := events.CreateSession(ctx, &s); err != nil {
			t.Fatal(err)
		}
		return s.SessionID
	}
	unread := track(7, `{"snapshot_box":{"x":10,"y":20,"w":30,"h":40}}`)
	fragment := track(1, `{}`)
	dismissMe := track(5, `{}`)
	read := track(9, `{"license_plate":"TS07JS9670"}`)

	listed := func() map[uuid.UUID]bool {
		t.Helper()
		rows, err := events.List(ctx, EventFilter{CameraID: &cam, Unread: true})
		if err != nil {
			t.Fatal(err)
		}
		got := map[uuid.UUID]bool{}
		for _, e := range rows {
			got[e.ID] = true
		}
		return got
	}
	q := listed()
	if !q[unread] || !q[dismissMe] || q[fragment] || q[read] || len(q) != 2 {
		t.Fatalf("unread queue = %v; want only the 7-frame and 5-frame tracks without a plate", q)
	}

	// A camera that is not a gate camera never feeds the queue; switching it to a gate role does.
	general := newGateCamera(t, ctx, cams, "it-general-"+uuid.NewString()[:8], "general")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM event_sessions WHERE camera_id = $1`, general)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id = $1`, general)
	})
	gs := models.EventSession{SessionID: uuid.New(), CameraID: general, ClassName: "motorcycle", Severity: models.SeverityLow,
		Status: "closed", StartedAt: time.Now().Add(-time.Minute), PeakConfidence: 0.9, FrameCount: 8,
		ThumbnailKey: &img, Metadata: json.RawMessage(`{}`)}
	if err := events.CreateSession(ctx, &gs); err != nil {
		t.Fatal(err)
	}
	listedFor := func(camID uuid.UUID) int {
		t.Helper()
		rows, err := events.List(ctx, EventFilter{CameraID: &camID, Unread: true})
		if err != nil {
			t.Fatal(err)
		}
		return len(rows)
	}
	if n := listedFor(general); n != 0 {
		t.Fatalf("a no-plate track on a general camera is queued (%d rows); want 0", n)
	}
	if _, err := pool.Exec(ctx, `UPDATE cameras SET gate_role = 'exit' WHERE id = $1`, general); err != nil {
		t.Fatal(err)
	}
	if n := listedFor(general); n != 1 {
		t.Fatalf("after switching the camera to exit the track is not queued (%d rows); want 1", n)
	}

	if _, err := events.IdentifyEvent(ctx, unread, "ka 05 mj 1234", "Ravi"); err != nil {
		t.Fatalf("identify: %v", err)
	}
	if _, err := events.IdentifyEvent(ctx, unread, "garbage", "Ravi"); !errors.Is(err, ErrInvalidPlate) {
		t.Errorf("identify with a bad plate: err=%v, want ErrInvalidPlate", err)
	}
	if _, err := events.IdentifyEvent(ctx, uuid.New(), "KA05MJ1234", "Ravi"); !errors.Is(err, ErrNotFound) {
		t.Errorf("identify unknown track: err=%v, want ErrNotFound", err)
	}
	if err := events.DismissEvent(ctx, dismissMe, "Ravi", "already_logged"); err != nil {
		t.Fatalf("dismiss: %v", err)
	}
	if q = listed(); len(q) != 0 {
		t.Errorf("queue after identify + dismiss = %v, want empty", q)
	}
	var dismissed map[string]any
	if err := pool.QueryRow(ctx, `SELECT metadata FROM event_sessions WHERE session_id = $1`, dismissMe).Scan(&dismissed); err != nil {
		t.Fatal(err)
	}
	if dismissed["review"] != "dismissed" || dismissed["review_reason"] != "already_logged" || dismissed["operator"] != "Ravi" {
		t.Errorf("track metadata after dismiss = %v", dismissed)
	}

	plate := "KA05MJ1234"
	visits, err := events.ListVehicleSessions(ctx, VehicleSessionFilter{Plate: &plate})
	if err != nil || len(visits) != 1 {
		t.Fatalf("visits for %s: %d, err=%v", plate, len(visits), err)
	}
	v := visits[0]
	if v.Status != "OPEN" || v.EntryReadBy == nil || *v.EntryReadBy != "Ravi" || v.EntryImage == nil || *v.EntryImage != img || v.EntryBox == nil {
		t.Errorf("identified visit = status %s read_by %v image %v box %v; want OPEN / Ravi / the track's snapshot and box", v.Status, v.EntryReadBy, v.EntryImage, v.EntryBox)
	}
	var meta map[string]any
	if err := pool.QueryRow(ctx, `SELECT metadata FROM event_sessions WHERE session_id = $1`, unread).Scan(&meta); err != nil {
		t.Fatal(err)
	}
	if meta["license_plate"] != plate || meta["read_by"] != "operator" || meta["operator"] != "Ravi" {
		t.Errorf("track metadata after identify = %v", meta)
	}

	if err := events.AcknowledgeVehicleSession(ctx, v.ID, "Ravi"); err != nil {
		t.Fatal(err)
	}
	visits, _ = events.ListVehicleSessions(ctx, VehicleSessionFilter{Plate: &plate})
	if visits[0].ReviewedBy == nil || *visits[0].ReviewedBy != "Ravi" || visits[0].ReviewedAt == nil || visits[0].Status != "OPEN" {
		t.Errorf("acknowledged visit = %+v; want reviewed_by Ravi with a time and the status untouched", visits[0])
	}
}

// A visit remembers the track that recorded each side (the first one wins) and the API reports how
// long the vehicle stood at that camera from the track: its length once it has closed, "live" before.
func TestVisitKeepsTrackLinksAndDwell(t *testing.T) {
	pool := testPool(t)
	ctx := context.Background()
	cams, events := NewCameraRepo(pool), NewEventRepo(pool)
	if _, err := events.EnsureOneOpenVisit(ctx); err != nil {
		t.Fatal(err)
	}
	entry := newGateCamera(t, ctx, cams, "it-dwell-in-"+uuid.NewString()[:8], "entry")
	exit := newGateCamera(t, ctx, cams, "it-dwell-out-"+uuid.NewString()[:8], "exit")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id = $1 OR exit_camera_id = $2`, entry, exit)
		_, _ = pool.Exec(ctx, `DELETE FROM event_sessions WHERE camera_id IN ($1, $2)`, entry, exit)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id IN ($1, $2)`, entry, exit)
	})
	plate := "TS09FT7218"
	now := time.Now().Truncate(time.Second)
	track := func(cam uuid.UUID, at time.Time) uuid.UUID {
		s := models.EventSession{SessionID: uuid.New(), CameraID: cam, ClassName: "truck", Severity: models.SeverityLow,
			Status: "active", StartedAt: at, PeakConfidence: 0.9, FrameCount: 1, Metadata: []byte(`{}`)}
		if err := events.CreateSession(ctx, &s); err != nil {
			t.Fatal(err)
		}
		return s.SessionID
	}
	in1, in2, out := track(entry, now), track(entry, now.Add(5*time.Second)), track(exit, now.Add(time.Minute))
	if id, _, err := events.ProcessLicensePlate(ctx, plate, "truck", entry, now, now, nil, nil, in1); err != nil || id == uuid.Nil {
		t.Fatalf("entry: id=%v err=%v", id, err)
	}
	// a second read of the open visit from another track keeps the first link
	if _, _, err := events.ProcessLicensePlate(ctx, plate, "truck", entry, now.Add(5*time.Second), now.Add(5*time.Second), nil, nil, in2); err != nil {
		t.Fatal(err)
	}
	if _, _, err := events.ProcessLicensePlate(ctx, plate, "truck", exit, now.Add(time.Minute), now.Add(time.Minute), nil, nil, out); err != nil {
		t.Fatal(err)
	}
	var gotIn, gotOut *uuid.UUID
	if err := pool.QueryRow(ctx, `SELECT entry_session_id, exit_session_id FROM vehicle_sessions WHERE plate_number = $1 AND entry_camera_id = $2`, plate, entry).Scan(&gotIn, &gotOut); err != nil {
		t.Fatal(err)
	}
	if gotIn == nil || *gotIn != in1 || gotOut == nil || *gotOut != out {
		t.Fatalf("track links = %v / %v, want %v / %v", gotIn, gotOut, in1, out)
	}
	// the entry track closed 14 s after it started; the exit track is still open, last seen 6 s in
	if err := events.UpdateSession(ctx, in1, now.Add(14*time.Second), 14, 0.9, 20); err != nil {
		t.Fatal(err)
	}
	if err := events.TouchSession(ctx, out, now.Add(time.Minute+6*time.Second)); err != nil {
		t.Fatal(err)
	}
	// a closed track keeps its end, an older sighting never moves the count back
	if err := events.TouchSession(ctx, in1, now.Add(time.Hour)); err != nil {
		t.Fatal(err)
	}
	if err := events.TouchSession(ctx, out, now.Add(time.Minute+2*time.Second)); err != nil {
		t.Fatal(err)
	}
	rows, err := events.ListVehicleSessions(ctx, VehicleSessionFilter{Plate: &plate})
	if err != nil || len(rows) != 1 {
		t.Fatalf("list: %d rows, err=%v", len(rows), err)
	}
	got := rows[0]
	if got.EntryDwellSeconds == nil || *got.EntryDwellSeconds != 14 || got.EntryDwellLive {
		t.Errorf("entry dwell = %v live=%v, want 14 / false", got.EntryDwellSeconds, got.EntryDwellLive)
	}
	if got.ExitDwellSeconds == nil || *got.ExitDwellSeconds != 6 || !got.ExitDwellLive {
		t.Errorf("exit dwell = %v live=%v, want 6 / true", got.ExitDwellSeconds, got.ExitDwellLive)
	}

	// An open track outlives its vehicle (SESSION_IDLE_SECONDS of grace): once the last sighting is older than 10 s the
	// dwell stays where it stopped but is no longer "so far"; a sighting a moment ago is live again.
	seenAgo := func(ago time.Duration) {
		t.Helper()
		if _, err := pool.Exec(ctx, `UPDATE event_sessions SET started_at = NOW() - INTERVAL '40 seconds', last_seen_at = NOW() - $1 * INTERVAL '1 second' WHERE session_id = $2`, ago.Seconds(), out); err != nil {
			t.Fatal(err)
		}
		rows, err := events.ListVehicleSessions(ctx, VehicleSessionFilter{Plate: &plate})
		if err != nil || len(rows) != 1 {
			t.Fatalf("list: %d rows, err=%v", len(rows), err)
		}
		got = rows[0]
	}
	seenAgo(30 * time.Second)
	if got.ExitDwellSeconds == nil || *got.ExitDwellSeconds != 10 || got.ExitDwellLive {
		t.Errorf("exit track last seen 30 s ago: dwell = %v live=%v, want 10 / false", got.ExitDwellSeconds, got.ExitDwellLive)
	}
	seenAgo(3 * time.Second)
	if got.ExitDwellSeconds == nil || *got.ExitDwellSeconds != 37 || !got.ExitDwellLive {
		t.Errorf("exit track last seen 3 s ago: dwell = %v live=%v, want 37 / true", got.ExitDwellSeconds, got.ExitDwellLive)
	}
	// A track that never recorded a sighting (written before last_seen_at existed) is not live, and its
	// visit must still be listed: a NULL flag would fail the row scan and hide the visit.
	if _, err := pool.Exec(ctx, `UPDATE event_sessions SET last_seen_at = NULL WHERE session_id = $1`, out); err != nil {
		t.Fatal(err)
	}
	rows, err = events.ListVehicleSessions(ctx, VehicleSessionFilter{Plate: &plate})
	if err != nil || len(rows) != 1 {
		t.Fatalf("a track without last_seen_at hides its visit: %d rows, err=%v", len(rows), err)
	}
	if rows[0].ExitDwellLive || rows[0].ExitDwellSeconds == nil || *rows[0].ExitDwellSeconds != 0 {
		t.Errorf("track without last_seen_at: dwell = %v live=%v, want 0 / false", rows[0].ExitDwellSeconds, rows[0].ExitDwellLive)
	}
}
