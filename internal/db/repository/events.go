package repository

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"regexp"
	"strings"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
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

type EventFilter struct {
	CameraID  *uuid.UUID
	ClassName *string
	Status    *string
	Severity  *string
	Since     *time.Time
	Limit     int
	Offset    int
}

func (r *EventRepo) List(ctx context.Context, f EventFilter) ([]models.Event, error) {
	if f.Limit == 0 {
		f.Limit = 100
	}
	// Select e.clip_key as the 11th column in the query
	rows, err := r.db.Query(ctx, `
		SELECT e.session_id, e.camera_id, e.class_name, e.metadata, e.severity, e.peak_confidence,
		       e.status, e.started_at, e.created_at,
		       c.name AS camera_name, e.clip_key
		FROM event_sessions e
		JOIN cameras c ON c.id = e.camera_id
		WHERE ($1::uuid IS NULL OR e.camera_id = $1)
		  AND ($2::text IS NULL OR e.class_name = $2)
		  AND ($3::text IS NULL OR e.status = $3)
		  AND ($4::text IS NULL OR e.severity = $4)
		  AND ($5::timestamptz IS NULL OR e.started_at >= $5)
		ORDER BY e.started_at DESC
		LIMIT $6 OFFSET $7`,
		f.CameraID, f.ClassName, f.Status, f.Severity, f.Since, f.Limit, f.Offset)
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
		var clipKey *string

		// Scan from the event_sessions columns including the newly fetched e.clip_key
		if err := rows.Scan(&sessionID, &e.CameraID, &className, &e.Metadata, &e.Severity, &confidence,
			&e.Status, &startedAt, &e.CreatedAt, &e.CameraName, &clipKey); err != nil {
			return nil, err
		}

		// Map to standard models.Event structure to keep other API routes and frontend intact
		e.ID = sessionID
		e.EventType = models.SituationLabel(className)
		e.Confidence = confidence
		e.OccurredAt = startedAt
		e.ClipPath = clipKey // Assign scanned S3 link to standard schema property

		events = append(events, e)
	}
	return events, rows.Err()
}

func (r *EventRepo) Create(ctx context.Context, e *models.Event) error {
	return r.db.QueryRow(ctx, `
		INSERT INTO events (camera_id, event_type, severity, confidence, status,
		                    frame_path, clip_path, metadata, occurred_at)
		VALUES ($1,$2,$3,$4,$5,$6,$7,$8,$9)
		RETURNING id, created_at`,
		e.CameraID, e.EventType, e.Severity, e.Confidence, e.Status,
		e.FramePath, e.ClipPath, e.Metadata, e.OccurredAt).
		Scan(&e.ID, &e.CreatedAt)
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
		`,status, id)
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
			status, started_at, peak_confidence, frame_count,
			thumbnail_key, metadata
		)
		VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10)
		ON CONFLICT (session_id) DO UPDATE SET
			metadata = EXCLUDED.metadata,
			peak_confidence = GREATEST(event_sessions.peak_confidence, EXCLUDED.peak_confidence),
			frame_count = EXCLUDED.frame_count
		RETURNING created_at`,
		s.SessionID, s.CameraID, s.ClassName, s.Severity,
		s.Status, s.StartedAt, s.PeakConfidence, s.FrameCount,
		s.ThumbnailKey, s.Metadata).
		Scan(&s.CreatedAt)
}

// UpdateSession closes a session, calculating its final duration on expiration, and links the S3 clip_key atomically
func (r *EventRepo) UpdateSession(ctx context.Context, sessionID uuid.UUID, endedAt time.Time, duration float64, peakConf float64, count int, clipKey *string) error {
	_, err := r.db.Exec(ctx, `
		UPDATE event_sessions
		SET status = 'closed', ended_at = $1, duration_seconds = $2, peak_confidence = $3, frame_count = $4, clip_key = $5
		WHERE session_id = $6`,
		endedAt, duration, peakConf, count, clipKey, sessionID)
	return err
}

// CreateFrame inserts a child frame into your partitioned TimescaleDB hypertable
func (r *EventRepo) CreateFrame(ctx context.Context, f *models.DetectionFrame) error {
	_, err := r.db.Exec(ctx, `
		INSERT INTO detection_frames (session_id, camera_id, captured_at, sequence_num, bbox_x, bbox_y, bbox_w, bbox_h, confidence, frame_key, raw_detections)
		VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11)`,
		f.SessionID, f.CameraID, f.CapturedAt, f.SequenceNum, f.BBoxX, f.BBoxY, f.BBoxW, f.BBoxH, f.Confidence, f.FrameKey, f.RawDetections)
	return err
}

// GetClipKey targets the event_sessions table specifically
func (r *EventRepo) GetClipKey(ctx context.Context, sessionID uuid.UUID) (string, error) {
	var key *string
	// Explicitly select only one column by name to avoid Scan errors from other fields
	err := r.db.QueryRow(ctx,
		"SELECT clip_key FROM event_sessions WHERE session_id = $1",
		sessionID).Scan(&key)

	if err != nil {
		return "", err
	}
	if key == nil || *key == "" {
		return "", nil
	}
	return *key, nil
}

var nonAlphanumeric = regexp.MustCompile(`[^a-zA-Z0-9]+`)

// ProcessLicensePlate executes a thread-safe, optimized plate event pipeline
func (r *EventRepo) ProcessLicensePlate(ctx context.Context, rawPlate string, vehicleType string, cameraID uuid.UUID, capturedAt time.Time,imageURL *string,) (uuid.UUID, string, error) {
	// 1. Sanitize OCR Noise
	plate := strings.ToUpper(nonAlphanumeric.ReplaceAllString(rawPlate, ""))
	if len(plate) < 4 {
		return uuid.Nil, "ignored", nil
	}
	// 2. Determine Gate Role
	var gateRole string
	_ = r.db.QueryRow(ctx, `SELECT COALESCE(gate_role, 'general') FROM cameras WHERE id = $1`, cameraID).Scan(&gateRole)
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
		err = tx.QueryRow(ctx, `
			UPDATE vehicle_sessions
			SET session_status = 'CLOSED', exit_time = $1, exit_camera_id = $2,  exit_image = $3, updated_at = NOW()
			WHERE id = (
				SELECT id FROM vehicle_sessions
				WHERE session_status = 'OPEN'
				  AND (plate_number = $4::text OR levenshtein(plate_number, $4::text) <= 2)
				ORDER BY entry_time DESC LIMIT 1
				FOR UPDATE SKIP LOCKED
			)
			RETURNING id`, capturedAt, cameraID,imageURL, plate).Scan(&sessionID)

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
					SET exit_time = $1, exit_image = COALESCE(exit_image, $2), updated_at = NOW()
					WHERE id = $3`,
					capturedAt, imageURL, sessionID)
			} else if errors.Is(err, pgx.ErrNoRows) {
				// 3. Brand new orphan: INSERT once with entry_time = NULL
				err = tx.QueryRow(ctx, `
					INSERT INTO vehicle_sessions (vehicle_type, plate_number, authorization_status, exit_camera_id, exit_time, entry_time, session_status, exit_image, updated_at)
					VALUES ($1, $2, 'unregistered_exit', $3, $4, NULL, 'ORPHAN_EXIT', $5, NOW())
					RETURNING id`, vehicleType, plate, cameraID, capturedAt, imageURL).Scan(&sessionID)
			}
		}

	//  ENTRY
	case "entry":
		var existingPlate string
		err = tx.QueryRow(ctx, `
			SELECT id, plate_number FROM vehicle_sessions
			WHERE session_status = 'OPEN'
			  AND entry_camera_id = $2
			  AND (
			      (plate_number = $3::text AND updated_at > $1::timestamptz - INTERVAL '30 seconds')
	              OR (entry_time > $1::timestamptz - INTERVAL '10 minutes' AND levenshtein(plate_number, $3::text) <= 2)
			  )
			ORDER BY entry_time DESC LIMIT 1
			FOR UPDATE SKIP LOCKED
		`, capturedAt, cameraID, plate).Scan(&sessionID, &existingPlate)

		if err == nil {
			// UPDATE existing row with the longer/better plate string AND bump updated_at
			bestPlate := existingPlate
			if len(plate) > len(existingPlate) {
				bestPlate = plate
			}
			_, err = tx.Exec(ctx, `
				UPDATE vehicle_sessions
				SET plate_number = $1, entry_image = COALESCE(entry_image, $3), updated_at = NOW()
				WHERE id = $2`,
				bestPlate, sessionID, imageURL)
		} else {
			// INSERT NEW SESSION
			err = tx.QueryRow(ctx, `
				INSERT INTO vehicle_sessions (vehicle_type, plate_number, authorization_status, entry_camera_id, entry_time, session_status,entry_image, updated_at)
				VALUES ($1, $2, 'authorized', $3, $4, 'OPEN', $5, NOW())
				RETURNING id`, vehicleType, plate, cameraID, capturedAt, imageURL).Scan(&sessionID)
		}

	case "general":
		err = tx.QueryRow(ctx, `
			SELECT id FROM vehicle_sessions
			WHERE session_status = 'OPEN'
			  AND (
			      plate_number = $2::text
			      OR (entry_time > $1::timestamptz - INTERVAL '10 minutes' AND levenshtein(plate_number, $2::text) <= 2)
			  )
			ORDER BY entry_time DESC LIMIT 1
			FOR UPDATE SKIP LOCKED`,
			capturedAt, plate).Scan(&sessionID)

		if err == nil {
			_, err = tx.Exec(ctx, `UPDATE vehicle_sessions SET updated_at = NOW() WHERE id = $1`, sessionID)
		}

	default:
		err = fmt.Errorf("unrecognized camera gate_role %q for camera %s", gateRole, cameraID)

	}

	if err != nil && !errors.Is(err, pgx.ErrNoRows) {
		return uuid.Nil, "error", err
	}

	_ = tx.Commit(ctx)
	return sessionID, gateRole, nil
}

// UpdateSessionMetadata safely updates the JSONB metadata column for late plate reads
func (r *EventRepo) UpdateSessionMetadata(ctx context.Context, sessionID uuid.UUID, plate string, authStatus string, vehicleSessionID uuid.UUID) error {
	metadataMap := map[string]interface{}{
		"license_plate": plate,
		"auth_status":   authStatus,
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
		SET metadata = $1
		WHERE session_id = $2`,
		metadataJSON, sessionID)

	return err
}

// ListVehicleSessions returns all vehicle entry/exit logs
func (r *EventRepo) ListVehicleSessions(ctx context.Context) ([]models.VehicleSession, error) {
	query := `SELECT id,plate_number,entry_time,exit_time,entry_camera_id,exit_camera_id,
			session_status,entry_image, exit_image,
			COALESCE(
				CASE
					WHEN exit_time IS NOT NULL AND entry_time IS NOT NULL THEN EXTRACT(EPOCH FROM (exit_time - entry_time))::bigint
					WHEN entry_time IS NOT NULL THEN EXTRACT(EPOCH FROM (NOW() - entry_time))::bigint
					ELSE 0
				END,
				0
			) AS duration_seconds
		FROM vehicle_sessions
		ORDER BY created_at DESC
	`
	rows, err := r.db.Query(ctx, query)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	// Initialize as empty slice (not nil) so JSON serializes to [] instead of null
	sessions := make([]models.VehicleSession, 0)

	for rows.Next() {
		var session models.VehicleSession
		err := rows.Scan(
			&session.ID,
			&session.LicensePlate,
			&session.EntryTime,
			&session.ExitTime,
			&session.EntryCameraID,
			&session.ExitCameraID,
			&session.Status,
			&session.EntryImage,
			&session.ExitImage,
			&session.DurationSeconds,
		)
		if err != nil {
			return nil, err
		}

		sessions = append(sessions, session)
	}
	if err := rows.Err(); err != nil {
		return nil, err
	}
	return sessions, nil
}

// // levenshtein calculates the edit distance between two strings (Flicker Issue Fuzzy Match)
// func levenshtein(s1, s2 string) int {
// 	lenS1 := len(s1)
// 	lenS2 := len(s2)
// 	matrix := make([][]int, lenS1+1)
// 	for i := range matrix {
// 		matrix[i] = make([]int, lenS2+1)
// 		matrix[i][0] = i
// 	}
// 	for j := 0; j <= lenS2; j++ {
// 		matrix[0][j] = j
// 	}
// 	for i := 1; i <= lenS1; i++ {
// 		for j := 1; j <= lenS2; j++ {
// 			cost := 0
// 			if s1[i-1] != s2[j-1] {
// 				cost = 1
// 			}
// 			minCost := matrix[i-1][j] + 1
// 			if matrix[i][j-1]+1 < minCost {
// 				minCost = matrix[i][j-1] + 1
// 			}
// 			if matrix[i-1][j-1]+cost < minCost {
// 				minCost = matrix[i-1][j-1] + cost
// 			}
// 			matrix[i][j] = minCost
// 		}
// 	}
// 	return matrix[lenS1][lenS2]
// }

// // isPointInPolygon uses the Ray-Casting algorithm to check if a car is inside a drawn zone
// func isPointInPolygon(point Point, polygon []Point) bool {
// 	inside := false
// 	j := len(polygon) - 1
// 	for i := 0; i < len(polygon); i++ {
// 		if (polygon[i].Y > point.Y) != (polygon[j].Y > point.Y) &&
// 			point.X < (polygon[j].X-polygon[i].X)*(point.Y-polygon[i].Y)/(polygon[j].Y-polygon[i].Y)+polygon[i].X {
// 			inside = !inside
// 		}
// 		j = i
// 	}
// 	return inside
// }

// // ProcessLicensePlate with True Polygon Spatial Math
// func (r *EventRepo) ProcessLicensePlate(ctx context.Context, plate string, cameraID uuid.UUID, carBox models.BBox) (string, error) {
// 	// 1. Calculate the Center of the Car
// 	carCenter := Point{
// 		X: float64(carBox.X) + (float64(carBox.W) / 2.0),
// 		Y: float64(carBox.Y) + (float64(carBox.H) / 2.0),
// 	}

// 	// 2. Fetch ALL zones drawn for this specific camera
// 	rows, err := r.db.Query(ctx, "SELECT id, zone_type, polygon FROM zones WHERE camera_id = $1", cameraID)
// 	if err != nil {
// 		return "UNAUTHORIZED", err
// 	}
// 	defer rows.Close()

// 	var activeZoneType string
// 	var activeZoneID *uuid.UUID

// 	// 3. SPATIAL CHECK: Loop through the zones and see which one the car is physically inside!
// 	for rows.Next() {
// 		var zID uuid.UUID
// 		var zType string
// 		var polyBytes []byte

// 		if err := rows.Scan(&zID, &zType, &polyBytes); err == nil {
// 			var polygon []Point
// 			// Convert JSONB polygon array into Go Points
// 			if err := json.Unmarshal(polyBytes, &polygon); err == nil {
// 				// If the car's center is inside this polygon, we found our zone!
// 				if isPointInPolygon(carCenter, polygon) {
// 					activeZoneType = zType
// 					activeZoneID = &zID
// 					break
// 				}
// 			}
// 		}
// 	}

// 	// 4. Check Authorization Registry
// 	var authStatus string
// 	err = r.db.QueryRow(ctx, "SELECT status FROM vehicle_registry WHERE plate_number = $1", plate).Scan(&authStatus)
// 	if err != nil {
// 		authStatus = "UNAUTHORIZED"
// 	} else {
// 		authStatus = "AUTHORIZED"
// 	}

// 	// 5. The State Machine (Only triggers if the car is ACTUALLY inside a drawn box!)
// 	switch activeZoneType {
// 	case "entry_gate":
// 		var exists bool
// 		_ = r.db.QueryRow(ctx, "SELECT EXISTS(SELECT 1 FROM vehicle_sessions WHERE plate_text = $1 AND status = 'OPEN')", plate).Scan(&exists)
// 		if !exists {
// 			_, _ = r.db.Exec(ctx, `INSERT INTO vehicle_sessions (camera_id, zone_id, plate_text, authorization_status, status, entry_time) VALUES ($1, $2, $3, $4, 'OPEN', NOW())`, cameraID, activeZoneID, plate, authStatus)
// 		}
// 	case "exit_gate":
// 		var sessionID uuid.UUID
// 		var entryTime time.Time
// 		err = r.db.QueryRow(ctx, "SELECT id, entry_time FROM vehicle_sessions WHERE plate_text = $1 AND status = 'OPEN' ORDER BY entry_time DESC LIMIT 1", plate).Scan(&sessionID, &entryTime)
// 		if err == nil {
// 			durationSecs := time.Since(entryTime).Seconds()
// 			_, _ = r.db.Exec(ctx, `UPDATE vehicle_sessions SET status = 'CLOSED', exit_time = NOW(), duration_secs = $1 WHERE id = $2`, durationSecs, sessionID)
// 		}
// 	}

// 	return authStatus, nil
// }
