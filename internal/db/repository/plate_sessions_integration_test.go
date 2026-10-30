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
	"os"
	"strings"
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
	entry := newGateCamera(t, ctx, cams, "it-entry-"+uuid.NewString()[:8], "entry")
	exit := newGateCamera(t, ctx, cams, "it-exit-"+uuid.NewString()[:8], "exit")
	t.Cleanup(func() {
		_, _ = pool.Exec(ctx, `DELETE FROM vehicle_sessions WHERE entry_camera_id = $1 OR exit_camera_id = $2`, entry, exit)
		_, _ = pool.Exec(ctx, `DELETE FROM cameras WHERE id IN ($1, $2)`, entry, exit)
	})
	now := time.Now()
	read := func(cam uuid.UUID, plate string, at time.Time) (uuid.UUID, string) {
		t.Helper()
		id, role, err := events.ProcessLicensePlate(ctx, plate, "truck", cam, at, nil)
		if err != nil {
			t.Fatalf("ProcessLicensePlate(%q): %v", plate, err)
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
