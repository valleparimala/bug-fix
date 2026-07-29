package repository

import (
	"context"
	// "encoding/json"
	"fmt"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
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
			SET metadata = jsonb_set(
				COALESCE(metadata, '{}'::jsonb), 
				'{acknowledged}', 'true'::jsonb
			)
			WHERE session_id = $1
		`, id)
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
		INSERT INTO event_sessions (session_id, camera_id, class_name, severity, status, started_at, peak_confidence, frame_count, thumbnail_key)
		VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9)
		RETURNING created_at`,
		s.SessionID, s.CameraID, s.ClassName, s.Severity, s.Status, s.StartedAt, s.PeakConfidence, s.FrameCount, s.ThumbnailKey).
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

// ProcessLicensePlate logs active vehicle entries into the vehicle_sessions table
func (r *EventRepo) ProcessLicensePlate(ctx context.Context, plate string, cameraID uuid.UUID, carBox models.BBox) (string, error) {
	// 1. Auto-create table if missing
	_, _ = r.db.Exec(ctx, `
		CREATE TABLE IF NOT EXISTS vehicle_sessions (
			id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
			plate_number TEXT NOT NULL,
			authorization_status TEXT NOT NULL,
			entry_camera_id UUID REFERENCES cameras(id) ON DELETE SET NULL,
			exit_camera_id UUID REFERENCES cameras(id) ON DELETE SET NULL,
			entry_zone_id UUID,
			exit_zone_id UUID,
			entry_time TIMESTAMPTZ NOT NULL DEFAULT NOW(),
			exit_time TIMESTAMPTZ,
			session_status TEXT NOT NULL DEFAULT 'OPEN',
			entry_image TEXT,
			exit_image TEXT,
			created_at TIMESTAMPTZ DEFAULT NOW(),
			updated_at TIMESTAMPTZ DEFAULT NOW()
		);
	`)

	// 2. Check if an OPEN session exists in the last 5 minutes (Deduplication)
	var exists bool
	_ = r.db.QueryRow(ctx, `
		SELECT EXISTS(
			SELECT 1 FROM vehicle_sessions 
			WHERE plate_number = $1 
			  AND session_status = 'OPEN'
			  AND entry_time > NOW() - INTERVAL '5 minutes'
		)`, plate).Scan(&exists)

	// 3. Store the number plate directly in PostgreSQL!
	if !exists {
		_, err := r.db.Exec(ctx, `
			INSERT INTO vehicle_sessions (plate_number, authorization_status, entry_camera_id, entry_time, session_status) 
			VALUES ($1, 'authorized', $2, NOW(), 'OPEN')`,
			plate, cameraID)
		if err != nil {
			return "unauthorized", err
		}
	}

	return "authorized", nil
}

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
