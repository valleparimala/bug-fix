package repository

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"log/slog"
	"strings"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
	platefmt "github.com/hanyaa/sentinel-ai/internal/plate"
	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgxpool"
)

type Point struct {
	X float64 `json:"x"`
	Y float64 `json:"y"`
}
type EventRepo struct {
	db *pgxpool.Pool
}

func NewEventRepo(db *pgxpool.Pool) *EventRepo {
	return &EventRepo{db: db}
}

// A track shorter than this is a tracker fragment (the same vehicle split in two), not a vehicle
// an operator has to identify; measured on the gate clips (fragments had 1-2 frames).
const unreadMinFrames = 3

// Only a gate camera's tracks reach the review queue, as only a gate camera writes the ledger
// (a `general` camera has no visit to open). The condition is read when the queue is listed, so a
// camera switched to entry/exit shows its earlier unread tracks from then on.
const unreadGateCamera = `(c.gate_role IN ('entry', 'exit') OR c.rtsp_url LIKE '/videos/%')`

type EventFilter struct {
	CameraID  *uuid.UUID
	ClassName *string
	Status    *string
	Severity  *string
	Since     *time.Time
	Unread    bool // closed vehicle tracks with no plate that an operator still has to identify
	Limit     int
	Offset    int
}

func (r *EventRepo) List(ctx context.Context, f EventFilter) ([]models.Event, error) {
	if f.Limit == 0 {
		f.Limit = 100
	}
	rows, err := r.db.Query(ctx, `
		SELECT e.session_id, e.camera_id, e.class_name, e.metadata, e.severity, e.peak_confidence,
		       e.status, e.started_at, e.created_at,
		       c.name AS camera_name, e.thumbnail_key, e.frame_count
		FROM event_sessions e
		JOIN cameras c ON c.id = e.camera_id
		WHERE ($1::uuid IS NULL OR e.camera_id = $1)
		  AND ($2::text IS NULL OR e.class_name = $2)
		  AND ($3::text IS NULL OR e.status = $3)
		  AND ($4::text IS NULL OR e.severity = $4)
		  AND ($5::timestamptz IS NULL OR e.started_at >= $5)
		  AND (NOT $8::boolean OR (`+unreadGateCamera+` AND e.status = 'closed' AND e.frame_count >= `+fmt.Sprint(unreadMinFrames)+`
		       AND NOT (COALESCE(e.metadata, '{}'::jsonb) ? 'license_plate')
		       AND COALESCE(e.metadata->>'review', '') <> 'dismissed'))
		ORDER BY e.started_at DESC
		LIMIT $6 OFFSET $7`,
		f.CameraID, f.ClassName, f.Status, f.Severity, f.Since, f.Limit, f.Offset, f.Unread)
	if err != nil {
		return nil, fmt.Errorf("list event sessions: %w", err)
	}
	defer rows.Close()

	var events []models.Event
	for rows.Next() {
		var e models.Event
		var sessionID uuid.UUID
		var className string
		var confidence float64
		var startedAt time.Time
		var snapshot *string

		if err := rows.Scan(&sessionID, &e.CameraID, &className, &e.Metadata, &e.Severity, &confidence,
			&e.Status, &startedAt, &e.CreatedAt, &e.CameraName, &snapshot, &e.FrameCount); err != nil {
			return nil, err
		}

		// Map to standard models.Event structure to keep other API routes and frontend intact
		e.ID = sessionID
		e.EventType = models.SituationLabel(className)
		e.Confidence = confidence
		e.OccurredAt = startedAt
		e.SnapshotURL = snapshot

		events = append(events, e)
	}
	return events, rows.Err()
}

func (r *EventRepo) UpdateStatus(ctx context.Context, id uuid.UUID, status string) error {
	if status == "acknowledged" || status == "closed" {
		_, err := r.db.Exec(ctx, `
			UPDATE event_sessions
			SET status = $1,metadata = jsonb_set(
				COALESCE(metadata, '{}'::jsonb),
				'{acknowledged}', 'true'::jsonb
			)
			WHERE session_id = $2
		`, status, id)
		if err != nil {
			return fmt.Errorf("failed to update status: %w", err)
		}
		return nil
	}
	return nil
}

// func (r *EventRepo) GetTotalCount(ctx context.Context) (int, int, error) {
// 	var total int
// 	err := r.db.QueryRow(ctx, "SELECT COUNT(*) FROM event_sessions").Scan(&total)
// 	if err != nil {
// 		return 0, 0, err
// 	}

// 	// Calculate "critical" alerts based on major incident types (e.g. animal/fight/fire)
// 	var critical int
// 	err = r.db.QueryRow(ctx, "SELECT COUNT(*) FROM event_sessions WHERE class_name IN ('fight', 'fire')").Scan(&critical)
// 	if err != nil {
// 		return 0, 0, err
// 	}

// 	return total, critical, nil
// }

// GetStats queries overall totals, critical alerts, and category breakdowns directly from PostgreSQL
func (r *EventRepo) GetStats(ctx context.Context) (*models.StatsResult, error) {
	var total, critical int

	// 1. Query totals and critical events using the database severity index
	err := r.db.QueryRow(ctx, `
		SELECT COUNT(*), COALESCE(COUNT(*) FILTER (WHERE severity = 'critical'), 0)
		FROM event_sessions`).
		Scan(&total, &critical)
	if err != nil {
		return nil, fmt.Errorf("query stats totals: %w", err)
	}

	// 2. Query counts grouped dynamically by category (class_name)
	rows, err := r.db.Query(ctx, `
		SELECT class_name, COUNT(*)
		FROM event_sessions
		GROUP BY class_name`)
	if err != nil {
		return nil, fmt.Errorf("query category stats: %w", err)
	}
	defer rows.Close()

	byCategory := make(map[string]int)
	for rows.Next() {
		var className string
		var count int
		if err := rows.Scan(&className, &count); err != nil {
			return nil, err
		}
		byCategory[className] = count
	}

	return &models.StatsResult{
		Total:      total,
		Critical:   critical,
		ByCategory: byCategory,
	}, nil
}

// CreateSession inserts a new active parent session record
func (r *EventRepo) CreateSession(ctx context.Context, s *models.EventSession) error {
	return r.db.QueryRow(ctx, `
		INSERT INTO event_sessions (
			session_id, camera_id, class_name, severity,
			status, started_at, last_seen_at, peak_confidence, frame_count,
			thumbnail_key, metadata
		)
		VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11)
		ON CONFLICT (session_id) DO UPDATE SET
			metadata = EXCLUDED.metadata,
			peak_confidence = GREATEST(event_sessions.peak_confidence, EXCLUDED.peak_confidence),
			frame_count = EXCLUDED.frame_count
		RETURNING created_at`,
		s.SessionID, s.CameraID, s.ClassName, s.Severity,
		s.Status, s.StartedAt, s.LastSeenAt, s.PeakConfidence, s.FrameCount,
		s.ThumbnailKey, s.Metadata).
		Scan(&s.CreatedAt)
}

// TouchSession records that an open session's vehicle was still in view at lastSeen. The archiver calls
// it a few seconds apart per track (not per frame), so the dashboard can count the time at the gate
// while the track is open. A closed session keeps its ended_at.
func (r *EventRepo) TouchSession(ctx context.Context, sessionID uuid.UUID, lastSeen time.Time) error {
	_, err := r.db.Exec(ctx, `
		UPDATE event_sessions SET last_seen_at = $1
		WHERE session_id = $2 AND status <> 'closed' AND (last_seen_at IS NULL OR last_seen_at < $1)`,
		lastSeen, sessionID)
	return err
}

// UpdateSession closes a session, calculating its final duration on expiration
func (r *EventRepo) UpdateSession(ctx context.Context, sessionID uuid.UUID, endedAt time.Time, duration float64, peakConf float64, count int) error {
	_, err := r.db.Exec(ctx, `
		UPDATE event_sessions
		SET status = 'closed', ended_at = $1, duration_seconds = $2, peak_confidence = $3, frame_count = $4
		WHERE session_id = $5`,
		endedAt, duration, peakConf, count, sessionID)
	return err
}

// sqlPlateCanon folds OCR look-alikes (O/0, B/8 ...) on the stored plate, so it compares with platefmt.Canon of a
// read. Two plates match only when they are equal or differ by look-alike characters; sequential fleet plates
// (AP39TA1234 / AP39TA1235) stay apart.
var sqlPlateCanon = fmt.Sprintf("translate(plate_number, '%s', '%s')", platefmt.ConfusableFrom, platefmt.ConfusableTo)

// withCanon fills the {canon} placeholder of a query with sqlPlateCanon.
func withCanon(query string) string { return strings.ReplaceAll(query, "{canon}", sqlPlateCanon) }

// openVisit is an OPEN visit: the vehicle entered and is inside. One per plate (EnsureOneOpenVisit).
// A PROLONGED visit (no exit after PROLONGED_AFTER_HOURS) is still waiting for its exit or for the
// operator, but it does not block a new entry: a truck that left unseen on Monday and comes back on
// Wednesday must get Wednesday's visit.
const openVisit = `session_status = 'OPEN'`

// EnsureOneOpenVisit makes the database refuse a second OPEN visit for one plate (look-alike characters
// folded), so a vehicle that is inside can never be entered twice, whatever the code path or timing. Safe
// to run on every start; the archiver runs it before it consumes events.
//
// Visits that already break the rule (left by builds without it) are cleaned up first, without inventing
// an exit: per plate the earliest OPEN visit stays (the real entry) and the later copies are marked
// DUPLICATE, which the API leaves out. Returns how many copies were marked.
func (r *EventRepo) EnsureOneOpenVisit(ctx context.Context) (int64, error) {
	tx, err := r.db.Begin(ctx)
	if err != nil {
		return 0, fmt.Errorf("one open visit: %w", err)
	}
	defer func() { _ = tx.Rollback(ctx) }()
	// The first version of the rule also covered PROLONGED visits, which blocked re-entries.
	if _, err := tx.Exec(ctx, `DROP INDEX IF EXISTS uq_vehicle_sessions_one_open_visit`); err != nil {
		return 0, fmt.Errorf("one open visit: drop the old index: %w", err)
	}
	tag, err := tx.Exec(ctx, withCanon(`
		UPDATE vehicle_sessions v
		SET session_status = 'DUPLICATE', updated_at = NOW()
		FROM (
			SELECT id, row_number() OVER (PARTITION BY {canon} ORDER BY entry_time ASC NULLS LAST, created_at ASC) AS n
			FROM vehicle_sessions
			WHERE `+openVisit+`
		) d
		WHERE v.id = d.id AND d.n > 1`))
	if err != nil {
		return 0, fmt.Errorf("one open visit: mark duplicates: %w", err)
	}
	if _, err := tx.Exec(ctx, withCanon(`
		CREATE UNIQUE INDEX IF NOT EXISTS uq_vehicle_sessions_one_open_entry
		ON vehicle_sessions (({canon})) WHERE `+openVisit)); err != nil {
		return 0, fmt.Errorf("one open visit: unique index: %w", err)
	}
	if err := tx.Commit(ctx); err != nil {
		return 0, fmt.Errorf("one open visit: %w", err)
	}
	return tag.RowsAffected(), nil
}

// ProcessLicensePlate records a plate read at a gate camera in the vehicle sessions. presenceStart is when
// the vehicle's current presence at this camera began (the incident's start): it tells a vehicle that has
// been standing at an entry camera since before its visit became PROLONGED from one that came back.
// EnsureGateColumns adds the columns of migrations 003, 004 and 005 (snapshot boxes, review fields,
// track links, last sighting) to databases created before they existed. Idempotent; the archiver calls
// it at start-up.
func (r *EventRepo) EnsureGateColumns(ctx context.Context) error {
	_, err := r.db.Exec(ctx, `ALTER TABLE vehicle_sessions
		ADD COLUMN IF NOT EXISTS entry_box JSONB,
		ADD COLUMN IF NOT EXISTS exit_box JSONB,
		ADD COLUMN IF NOT EXISTS entry_read_by TEXT,
		ADD COLUMN IF NOT EXISTS exit_read_by TEXT,
		ADD COLUMN IF NOT EXISTS reviewed_by TEXT,
		ADD COLUMN IF NOT EXISTS reviewed_at TIMESTAMPTZ,
		ADD COLUMN IF NOT EXISTS entry_session_id UUID,
		ADD COLUMN IF NOT EXISTS exit_session_id UUID`)
	if err != nil {
		return fmt.Errorf("gate columns: %w", err)
	}
	if _, err := r.db.Exec(ctx, `ALTER TABLE event_sessions ADD COLUMN IF NOT EXISTS last_seen_at TIMESTAMPTZ`); err != nil {
		return fmt.Errorf("gate columns: %w", err)
	}
	return nil
}

// imageBox is where the vehicle is in imageURL (percent of the frame); nil when unknown.
// trackID is the track (event_sessions.session_id) this read came from, uuid.Nil when unknown; the
// visit keeps the first track of each side, so the dashboard can show how long the vehicle stood there.
func (r *EventRepo) ProcessLicensePlate(ctx context.Context, rawPlate string, vehicleType string, cameraID uuid.UUID, capturedAt time.Time, presenceStart time.Time, imageURL *string, imageBox *models.BBox, trackID uuid.UUID) (uuid.UUID, string, error) {
	// 1. Repair OCR look-alikes by position and reject anything that is not an Indian plate
	plate, ok := platefmt.Normalize(rawPlate)
	if !ok {
		return uuid.Nil, "ignored", nil
	}
	plateCanon := platefmt.Canon(plate)
	var track *uuid.UUID
	if trackID != uuid.Nil {
		track = &trackID
	}
	// 2. Determine Gate Role
	// Legacy rows hold 'none' (the column default) or a differently written role ("Entry"): read them as the
	// role they mean instead of failing every plate of that camera. The API only accepts the three roles.
	var gateRole string
	var isUploadedVideo bool

	roleErr := r.db.QueryRow(ctx, `
    SELECT
        lower(trim(COALESCE(gate_role, ''))),
        COALESCE(rtsp_url LIKE '/videos/%', false)
    FROM cameras
    WHERE id = $1
`, cameraID).Scan(&gateRole, &isUploadedVideo)

	if roleErr != nil {
		return uuid.Nil, "error", roleErr
	}

	if isUploadedVideo {
		return uuid.Nil, "general", nil
	}

	if gateRole == "" || gateRole == "none" {
		gateRole = "general"
	}
	// 3. Initiate Transaction to prevent frame-burst race conditions
	tx, err := r.db.BeginTx(ctx, pgx.TxOptions{IsoLevel: pgx.ReadCommitted})
	if err != nil {
		return uuid.Nil, "error", err
	}
	defer tx.Rollback(ctx)
	var sessionID uuid.UUID

	switch gateRole {
	// EXIT GATE LOGIC
	case "exit":
		err = tx.QueryRow(ctx, withCanon(`
			UPDATE vehicle_sessions
			SET session_status = 'CLOSED', exit_time = $1, exit_camera_id = $2,  exit_image = $3, exit_session_id = $6, updated_at = NOW()
			WHERE id = (
				SELECT id FROM vehicle_sessions
				WHERE session_status IN ('OPEN', 'PROLONGED')
				  AND (plate_number = $4::text OR {canon} = $5::text)
				ORDER BY (plate_number = $4::text) DESC, entry_time DESC LIMIT 1
				FOR UPDATE SKIP LOCKED
			)
			RETURNING id`), capturedAt, cameraID, imageURL, plate, plateCanon, track).Scan(&sessionID)
		if err == nil {
			slog.Info("exit recorded", "plate", plate, "visit", sessionID, "camera", cameraID)
		}
		//Checks if an earlier frame ALREADY closed this car in the last 60s!
		if errors.Is(err, pgx.ErrNoRows) {
			err = tx.QueryRow(ctx, withCanon(`
				SELECT id FROM vehicle_sessions
				WHERE session_status = 'CLOSED'
				  AND exit_camera_id = $2
				  AND (plate_number = $3::text OR {canon} = $4::text)
				  AND updated_at > $1::timestamptz - INTERVAL '60 seconds'
				ORDER BY exit_time DESC LIMIT 1
				FOR UPDATE SKIP LOCKED
			`), capturedAt, cameraID, plate, plateCanon).Scan(&sessionID)

			if err == nil {
				_, err = tx.Exec(ctx, `UPDATE vehicle_sessions SET updated_at = NOW() WHERE id = $1`, sessionID)
			}
		}

		if errors.Is(err, pgx.ErrNoRows) {
			// 1. Check if we already logged this orphan exit in the last 30 seconds
			err = tx.QueryRow(ctx, `
				SELECT id FROM vehicle_sessions
				WHERE session_status = 'ORPHAN_EXIT'
				  AND exit_camera_id = $2
				  AND plate_number = $3::text
				  AND updated_at > $1::timestamptz - INTERVAL '30 seconds'
				ORDER BY exit_time DESC LIMIT 1
				FOR UPDATE SKIP LOCKED`,
				capturedAt, cameraID, plate).Scan(&sessionID)

			if err == nil {
				// 2. Already logged! Just refresh timestamp, DO NOT insert duplicate row
				_, err = tx.Exec(ctx, `
					UPDATE vehicle_sessions
					SET exit_time = $1, exit_image = COALESCE(exit_image, $2), exit_session_id = COALESCE(exit_session_id, $4), updated_at = NOW()
					WHERE id = $3`,
					capturedAt, imageURL, sessionID, track)
			} else if errors.Is(err, pgx.ErrNoRows) {
				// 3. Brand new orphan: INSERT once with entry_time = NULL
				err = tx.QueryRow(ctx, `
					INSERT INTO vehicle_sessions (vehicle_type, plate_number, authorization_status, exit_camera_id, exit_time, entry_time, session_status, exit_image, exit_session_id, updated_at)
					VALUES ($1, $2, 'unregistered_exit', $3, $4, NULL, 'ORPHAN_EXIT', $5, $6, NOW())
					RETURNING id`, vehicleType, plate, cameraID, capturedAt, imageURL, track).Scan(&sessionID)
				if err == nil {
					slog.Info("orphan exit recorded", "plate", plate, "visit", sessionID, "camera", cameraID)
				}
			}
		}

	//  ENTRY
	case "entry":
		// One open visit per plate: a vehicle already inside (OPEN, the same or a look-alike plate, read
		// by any entry camera, however long ago) is the same visit; the read refreshes it and never adds a
		// row. A PROLONGED visit is the same visit only if it was refreshed during this presence at the
		// camera (a truck standing in front of it for 30 h). Otherwise the vehicle has come back: it gets a
		// new visit and the prolonged one stays for the exit camera or the operator (Review). The exit is
		// never guessed: only an exit camera ends a visit.
		if presenceStart.IsZero() {
			presenceStart = capturedAt
		}
		var existingPlate string
		err = tx.QueryRow(ctx, withCanon(`
			SELECT id, plate_number FROM vehicle_sessions
			WHERE (`+openVisit+` OR (session_status = 'PROLONGED' AND updated_at >= $3::timestamptz))
			  AND (plate_number = $1::text OR {canon} = $2::text)
			ORDER BY (`+openVisit+`) DESC, (plate_number = $1::text) DESC, entry_time ASC LIMIT 1
			FOR UPDATE`), plate, plateCanon, presenceStart).Scan(&sessionID, &existingPlate)

		switch {
		case err == nil:
			_, err = tx.Exec(ctx, `
				UPDATE vehicle_sessions
				SET entry_image = COALESCE(entry_image, $2), entry_session_id = COALESCE(entry_session_id, $3), updated_at = NOW()
				WHERE id = $1`,
				sessionID, imageURL, track)
			if err == nil {
				slog.Info("entry already open", "plate", plate, "stored_plate", existingPlate, "visit", sessionID, "camera", cameraID)
			}
		case errors.Is(err, pgx.ErrNoRows):
			// New visit. The unique index of EnsureOneOpenVisit turns a concurrent second insert of
			// the same plate into a refresh of the visit the first one created.
			var inserted bool
			err = tx.QueryRow(ctx, withCanon(`
				INSERT INTO vehicle_sessions (vehicle_type, plate_number, authorization_status, entry_camera_id, entry_time, session_status, entry_image, entry_session_id, updated_at)
				VALUES ($1, $2, 'authorized', $3, $4, 'OPEN', $5, $6, NOW())
				ON CONFLICT (({canon})) WHERE `+openVisit+`
				DO UPDATE SET updated_at = NOW()
				RETURNING id, (xmax = 0)`), vehicleType, plate, cameraID, capturedAt, imageURL, track).Scan(&sessionID, &inserted)
			if err == nil && inserted {
				slog.Info("entry recorded", "plate", plate, "visit", sessionID, "camera", cameraID)
			} else if err == nil {
				slog.Info("entry already open", "plate", plate, "visit", sessionID, "camera", cameraID)
			}
		}

	case "general":
		err = tx.QueryRow(ctx, withCanon(`
			SELECT id FROM vehicle_sessions
			WHERE session_status IN ('OPEN', 'PROLONGED')
			  AND (
			      plate_number = $2::text
			      OR (entry_time > $1::timestamptz - INTERVAL '10 minutes' AND {canon} = $3::text)
			  )
			ORDER BY (plate_number = $2::text) DESC, entry_time DESC LIMIT 1
			FOR UPDATE SKIP LOCKED`),
			capturedAt, plate, plateCanon).Scan(&sessionID)

		if err == nil {
			_, err = tx.Exec(ctx, `UPDATE vehicle_sessions SET updated_at = NOW() WHERE id = $1`, sessionID)
		}

	default:
		err = fmt.Errorf("unrecognized camera gate_role %q for camera %s", gateRole, cameraID)

	}

	if err != nil && !errors.Is(err, pgx.ErrNoRows) {
		return uuid.Nil, "error", err
	}
	// The box belongs to the snapshot stored for this side of the visit; the first one stays, like the image.
	if sessionID != uuid.Nil && imageURL != nil && imageBox != nil {
		boxJSON, _ := json.Marshal(imageBox)
		side := "entry"
		if gateRole == "exit" {
			side = "exit"
		}
		_, err = tx.Exec(ctx, `UPDATE vehicle_sessions SET `+side+`_box = COALESCE(`+side+`_box, $1::jsonb)
			WHERE id = $2 AND `+side+`_image = $3`, boxJSON, sessionID, *imageURL)
		if err != nil {
			return uuid.Nil, "error", fmt.Errorf("snapshot box: %w", err)
		}
	}

	_ = tx.Commit(ctx)
	return sessionID, gateRole, nil
}

// UpdateSessionMetadata safely updates the JSONB metadata column for late plate reads
func (r *EventRepo) UpdateSessionMetadata(ctx context.Context, sessionID uuid.UUID, plate string, authStatus string, vehicleSessionID uuid.UUID, snapshotBox *models.BBox) error {
	metadataMap := map[string]interface{}{
		"license_plate": plate,
		"auth_status":   authStatus,
	}
	if snapshotBox != nil { // the plate frame replaced the snapshot, so its box moves with it
		metadataMap["snapshot_box"] = snapshotBox
	}

	if vehicleSessionID != uuid.Nil {
		metadataMap["vehicle_session_id"] = vehicleSessionID.String()
	}

	metadataJSON, err := json.Marshal(metadataMap)
	if err != nil {
		return err
	}

	_, err = r.db.Exec(ctx, `
		UPDATE event_sessions
		SET metadata = COALESCE(metadata, '{}'::jsonb) || $1::jsonb
		WHERE session_id = $2`,
		metadataJSON, sessionID)

	return err
}

// UpdateOCRCandidate stores an unconfirmed OCR result for the Review Queue.
// It does not modify confirmed plates or vehicle sessions.
func (r *EventRepo) UpdateOCRCandidate(
	ctx context.Context,
	sessionID uuid.UUID,
	candidate string,
	confidence float64,
) error {
	candidate = strings.TrimSpace(candidate)

	if candidate == "" || !(confidence > 0 && confidence <= 1) {
		return nil
	}

	metadataMap := map[string]interface{}{
		"ocr_candidate":            candidate,
		"ocr_candidate_confidence": confidence,
	}

	metadataJSON, err := json.Marshal(metadataMap)
	if err != nil {
		return err
	}

	_, err = r.db.Exec(ctx, `
		UPDATE event_sessions
		SET metadata = COALESCE(metadata, '{}'::jsonb) || $1::jsonb
		WHERE session_id = $2
		  AND NOT (COALESCE(metadata, '{}'::jsonb) ? 'license_plate')
		  AND COALESCE(metadata->>'review', '') <> 'dismissed'
		  AND COALESCE(
			(metadata->>'ocr_candidate_confidence')::double precision,
			0
		  ) < $3`,
		metadataJSON,
		sessionID,
		confidence,
	)

	return err
}

// ListVehicleSessions returns all vehicle entry/exit logs
// VehicleSessionFilter narrows ListVehicleSessions. Nil pointers mean "no filter";
// Limit 0 means the default page.

type VehicleSessionFilter struct {
	Since  *time.Time // visits with an entry or an exit at or after this time
	Status *string    // OPEN, CLOSED, PROLONGED or ORPHAN_EXIT
	Plate  *string    // plate contains this text (case and spaces ignored)
	Limit  int
	Offset int
}

// The dashboards poll this list every few seconds, so it is always bounded.
const (
	vehicleSessionsDefaultLimit = 1000
	vehicleSessionsMaxLimit     = 5000
)

func (r *EventRepo) ListVehicleSessions(ctx context.Context, f VehicleSessionFilter) ([]models.VehicleSession, error) {
	if f.Limit <= 0 {
		f.Limit = vehicleSessionsDefaultLimit
	}
	if f.Limit > vehicleSessionsMaxLimit {
		f.Limit = vehicleSessionsMaxLimit
	}
	if f.Offset < 0 {
		f.Offset = 0
	}
	var plate *string
	if f.Plate != nil {
		if p := strings.ToUpper(strings.ReplaceAll(*f.Plate, " ", "")); p != "" {
			like := "%" + p + "%"
			plate = &like
		}
	}
	query := `SELECT v.id,v.vehicle_type, v.plate_number,v.authorization_status,  v.entry_time, v.exit_time, v.entry_camera_id, v.exit_camera_id,
			c1.name AS entry_camera_name, c2.name AS exit_camera_name,
			v.session_status, v.entry_image, v.exit_image, v.entry_box, v.exit_box,
			v.entry_read_by, v.exit_read_by, v.reviewed_by, v.reviewed_at,
			COALESCE(CASE WHEN v.exit_time IS NOT NULL AND v.entry_time IS NOT NULL THEN EXTRACT(EPOCH FROM (v.exit_time - v.entry_time))::bigint
					WHEN v.entry_time IS NOT NULL THEN EXTRACT(EPOCH FROM (NOW() - v.entry_time))::bigint
					ELSE 0
				END, 0
			) AS duration_seconds,
			-- how long the vehicle stood at each camera: its track's first sighting to its last one so far
			-- (the archiver touches last_seen_at while the track is open) or to its end once it closed.
			-- "Live" means the vehicle was seen in the last 10 s: an open track outlives the vehicle by SESSION_IDLE_SECONDS (90 s as shipped).
			EXTRACT(EPOCH FROM (COALESCE(t1.ended_at, t1.last_seen_at, t1.started_at) - t1.started_at))::bigint AS entry_dwell_seconds,
			(t1.session_id IS NOT NULL AND t1.ended_at IS NULL AND t1.last_seen_at IS NOT NULL AND t1.last_seen_at > NOW() - INTERVAL '10 seconds') AS entry_dwell_live,
			EXTRACT(EPOCH FROM (COALESCE(t2.ended_at, t2.last_seen_at, t2.started_at) - t2.started_at))::bigint AS exit_dwell_seconds,
			(t2.session_id IS NOT NULL AND t2.ended_at IS NULL AND t2.last_seen_at IS NOT NULL AND t2.last_seen_at > NOW() - INTERVAL '10 seconds') AS exit_dwell_live
		FROM vehicle_sessions v
		LEFT JOIN cameras c1 ON c1.id = v.entry_camera_id
		LEFT JOIN cameras c2 ON c2.id = v.exit_camera_id
		LEFT JOIN event_sessions t1 ON t1.session_id = v.entry_session_id
		LEFT JOIN event_sessions t2 ON t2.session_id = v.exit_session_id
		WHERE v.session_status <> 'DUPLICATE' -- copies cleaned up by EnsureOneOpenVisit
		  AND ($1::timestamptz IS NULL OR v.entry_time >= $1 OR v.exit_time >= $1)
		  AND ($2::text IS NULL OR v.session_status = $2)
		  AND ($3::text IS NULL OR v.plate_number ILIKE $3)
		ORDER BY v.created_at DESC
		LIMIT $4 OFFSET $5
	`
	rows, err := r.db.Query(ctx, query, f.Since, f.Status, plate, f.Limit, f.Offset)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	sessions := make([]models.VehicleSession, 0)
	for rows.Next() {
		var s models.VehicleSession
		err := rows.Scan(
			&s.ID, &s.VehicleType, &s.LicensePlate, &s.AuthorizationStatus, &s.EntryTime, &s.ExitTime,
			&s.EntryCameraID, &s.ExitCameraID, &s.EntryCameraName, &s.ExitCameraName,
			&s.Status, &s.EntryImage, &s.ExitImage, &s.EntryBox, &s.ExitBox,
			&s.EntryReadBy, &s.ExitReadBy, &s.ReviewedBy, &s.ReviewedAt, &s.DurationSeconds,
			&s.EntryDwellSeconds, &s.EntryDwellLive, &s.ExitDwellSeconds, &s.ExitDwellLive,
		)
		if err == nil {
			sessions = append(sessions, s)
		}
	}
	return sessions, nil
}

// maxDuration as PROLONGED
func (r *EventRepo) SweepProlongedSessions(ctx context.Context, maxDuration time.Duration) (int64, error) {
	cutoffTime := time.Now().Add(-maxDuration)
	result, err := r.db.Exec(ctx, `
		UPDATE vehicle_sessions
		SET session_status = 'PROLONGED', updated_at = NOW()
		WHERE session_status = 'OPEN'
		  AND entry_time IS NOT NULL
		  AND entry_time < $1`,
		cutoffTime)
	if err != nil {
		return 0, fmt.Errorf("sweep prolonged sessions: %w", err)
	}
	return result.RowsAffected(), nil
}

// Review queue (operator actions on the gate wallboard).

var (
	ErrNotFound     = errors.New("not found")
	ErrInvalidPlate = errors.New("not an Indian plate")
)

// IdentifyEvent records a plate the operator read off the snapshot of a track the OCR missed. It
// runs the same gate ledger as an automatic read (ProcessLicensePlate with the track's camera,
// time, snapshot and box), so the visit is created or closed exactly as it would have been, then
// marks the track and the visit as read by the operator. Returns the visit it touched.
func (r *EventRepo) IdentifyEvent(ctx context.Context, sessionID uuid.UUID, rawPlate string, operator string) (uuid.UUID, error) {
	plate, ok := platefmt.Normalize(rawPlate)
	if !ok {
		return uuid.Nil, ErrInvalidPlate
	}
	var (
		cameraID  uuid.UUID
		className string
		startedAt time.Time
		snapshot  *string
		boxJSON   []byte
	)
	err := r.db.QueryRow(ctx, `
		SELECT camera_id, class_name, started_at, thumbnail_key, metadata->'snapshot_box'
		FROM event_sessions WHERE session_id = $1`, sessionID).Scan(&cameraID, &className, &startedAt, &snapshot, &boxJSON)
	if errors.Is(err, pgx.ErrNoRows) {
		return uuid.Nil, ErrNotFound
	}
	if err != nil {
		return uuid.Nil, fmt.Errorf("identify: load track: %w", err)
	}
	var box *models.BBox
	if len(boxJSON) > 0 {
		var b models.BBox
		if json.Unmarshal(boxJSON, &b) == nil {
			box = &b
		}
	}
	visitID, gateRole, err := r.ProcessLicensePlate(ctx, plate, className, cameraID, startedAt, startedAt, snapshot, box, sessionID)
	if err != nil {
		return uuid.Nil, fmt.Errorf("identify: ledger: %w", err)
	}
	meta := map[string]interface{}{
		"license_plate": plate,
		"auth_status":   "authorized",
		"gate_role":     gateRole,
		"read_by":       "operator",
		"operator":      operator,
		"identified_at": time.Now().UTC().Format(time.RFC3339),
	}
	if visitID != uuid.Nil {
		meta["vehicle_session_id"] = visitID.String()
	}
	metaJSON, _ := json.Marshal(meta)
	if _, err := r.db.Exec(ctx, `UPDATE event_sessions SET metadata = COALESCE(metadata, '{}'::jsonb) || $1::jsonb WHERE session_id = $2`, metaJSON, sessionID); err != nil {
		return uuid.Nil, fmt.Errorf("identify: track metadata: %w", err)
	}
	if visitID != uuid.Nil && (gateRole == "entry" || gateRole == "exit") {
		if _, err := r.db.Exec(ctx, `UPDATE vehicle_sessions SET `+gateRole+`_read_by = COALESCE(`+gateRole+`_read_by, $1), updated_at = NOW() WHERE id = $2`, operator, visitID); err != nil {
			return uuid.Nil, fmt.Errorf("identify: visit read_by: %w", err)
		}
	}
	return visitID, nil
}

// DismissEvent takes a track out of the review queue without a plate. reason says why (the wallboard's
// "not_a_vehicle" or "already_logged": the same vehicle is in the log from another track of the same
// pass), so split tracks can be counted later. The track itself is kept and the visit log is not touched.
func (r *EventRepo) DismissEvent(ctx context.Context, sessionID uuid.UUID, operator string, reason string) error {
	meta, _ := json.Marshal(map[string]interface{}{
		"review":        "dismissed",
		"review_reason": reason,
		"operator":      operator,
		"dismissed_at":  time.Now().UTC().Format(time.RFC3339),
	})
	tag, err := r.db.Exec(ctx, `UPDATE event_sessions SET metadata = COALESCE(metadata, '{}'::jsonb) || $1::jsonb WHERE session_id = $2`, meta, sessionID)
	if err != nil {
		return fmt.Errorf("dismiss: %w", err)
	}
	if tag.RowsAffected() == 0 {
		return ErrNotFound
	}
	return nil
}

// AcknowledgeVehicleSession marks a prolonged or orphan visit as seen by an operator. The visit's
// status does not change: an exit is never invented for it.
func (r *EventRepo) AcknowledgeVehicleSession(ctx context.Context, id uuid.UUID, operator string) error {
	tag, err := r.db.Exec(ctx, `UPDATE vehicle_sessions SET reviewed_by = $1, reviewed_at = NOW(), updated_at = NOW() WHERE id = $2`, operator, id)
	if err != nil {
		return fmt.Errorf("acknowledge visit: %w", err)
	}
	if tag.RowsAffected() == 0 {
		return ErrNotFound
	}
	return nil
}

// UpdateSessionSnapshot persists the recovered vehicle snapshot.
func (r *EventRepo) UpdateSessionSnapshot(
	ctx context.Context,
	sessionID uuid.UUID,
	snapshotURL string,
	snapshotBox *models.BBox,
) error {
	if strings.TrimSpace(snapshotURL) == "" {
		return fmt.Errorf("snapshot URL is empty")
	}

	if snapshotBox == nil {
		return fmt.Errorf("snapshot bounding box is missing")
	}

	metadataJSON, err := json.Marshal(map[string]interface{}{
		"snapshot_box": snapshotBox,
	})
	if err != nil {
		return err
	}

	result, err := r.db.Exec(ctx, `
		UPDATE event_sessions
		SET thumbnail_key = $1,
		    metadata = COALESCE(metadata, '{}'::jsonb) || $2::jsonb
		WHERE session_id = $3`,
		snapshotURL,
		metadataJSON,
		sessionID,
	)

	if err != nil {
		return err
	}

	if result.RowsAffected() == 0 {
		return fmt.Errorf("snapshot session not found: %s", sessionID)
	}

	return nil
}
