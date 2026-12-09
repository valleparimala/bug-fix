package models

import (
	"time"

	"github.com/google/uuid"
)

type SituationLabel string

const (
	SituationVehicleDetected     SituationLabel = "vehicle_detected"
	SituationPlateRecognized     SituationLabel = "plate_recognized"
	SituationAuthorizedVehicle   SituationLabel = "authorized_vehicle"
	SituationUnauthorizedVehicle SituationLabel = "unauthorized_vehicle"
)

type Severity string

const (
	SeverityLow      Severity = "low"
	SeverityWarning  Severity = "warning"
	SeverityCritical Severity = "critical"
)

// BBox holds bounding box coordinates (x, y, width, height) in pixels.
type BBox struct {
	X int `json:"x"`
	Y int `json:"y"`
	W int `json:"w"`
	H int `json:"h"`
}

type Detection struct {
	ClassName       string   `json:"class_name"`
	Confidence      float64  `json:"confidence"`
	BBox            BBox     `json:"bbox"`
	TrackID         *int     `json:"track_id,omitempty"`
	StableVehicleID *string  `json:"stable_vehicle_id,omitempty"`
	LicensePlate    *string  `json:"license_plate,omitempty"`
	FirstSeen       *float64 `json:"first_seen,omitempty"`

	// Unconfirmed OCR candidate for the Review Queue.
	OCRCandidate           string  `json:"ocr_candidate,omitempty"`
	OCRCandidateConfidence float64 `json:"ocr_candidate_confidence,omitempty"`
}

// DetectionEvent is the canonical message published to RabbitMQ after inference.
type DetectionEvent struct {
	EventID    uuid.UUID        `json:"event_id"`
	CameraID   string           `json:"camera_id"`
	Timestamp  float64          `json:"timestamp"`
	FPSActual  *float64         `json:"fps_actual,omitempty"`
	Detections []Detection      `json:"detections"`
	Situations []SituationLabel `json:"situations"`
	FrameData  string           `json:"frame_data,omitempty"` // receive Base64 bytes
	IsAlert    bool             `json:"is_alert"`
}

// FrameMessage is a live-view picture published by the edge service on frames.full.<camera_id>.
type FrameMessage struct {
	CameraID  string  `json:"camera_id"`
	Timestamp float64 `json:"timestamp"`
	FrameData []byte  `json:"frame_data"` // JPEG bytes (base64 in the JSON)
	Width     int     `json:"width"`
	Height    int     `json:"height"`
	FrameSeq  int64   `json:"frame_seq"`
}

// --- DB entities ---

type Camera struct {
	ID        uuid.UUID `json:"id" db:"id"`
	Name      string    `json:"name" db:"name"`
	RTSPURL   string    `json:"rtsp_url" db:"rtsp_url"`
	AIRTSPURL string    `json:"ai_rtsp_url,omitempty" db:"ai_rtsp_url"` // deprecated: always empty (the API clears it), the AI reads the main stream rtsp_url
	Location  string    `json:"location" db:"location"`
	Status    string    `json:"status" db:"status"`
	FPSTarget int       `json:"fps_target" db:"fps_target"`
	GateRole  string    `json:"gate_role" db:"gate_role"`
	CreatedAt time.Time `json:"created_at" db:"created_at"`
	UpdatedAt time.Time `json:"updated_at" db:"updated_at"`
}

type Event struct {
	ID          uuid.UUID      `json:"id" db:"id"`
	CameraID    uuid.UUID      `json:"camera_id" db:"camera_id"`
	EventType   SituationLabel `json:"event_type" db:"event_type"`
	Severity    Severity       `json:"severity" db:"severity"`
	Confidence  float64        `json:"confidence" db:"confidence"`
	Status      string         `json:"status" db:"status"`
	SnapshotURL *string        `json:"snapshot_url,omitempty"` // local snapshot path, served under /media/
	FrameCount  int            `json:"frame_count,omitempty"`
	Metadata    interface{}    `json:"metadata,omitempty" db:"metadata"`
	OccurredAt  time.Time      `json:"occurred_at" db:"occurred_at"`
	CreatedAt   time.Time      `json:"created_at" db:"created_at"`

	// Joined
	CameraName *string `json:"camera_name,omitempty" db:"camera_name"`
}

// ── Event Session Models (For Stateful Session Manager) ──────────────────────

type EventSession struct {
	SessionID       uuid.UUID   `json:"session_id" db:"session_id"`
	CameraID        uuid.UUID   `json:"camera_id" db:"camera_id"`
	ClassName       string      `json:"class_name" db:"class_name"`
	Severity        Severity    `json:"severity" db:"severity"`
	Status          string      `json:"status" db:"status"` // active | cooling_down | closed
	StartedAt       time.Time   `json:"started_at" db:"started_at"`
	LastSeenAt      *time.Time  `json:"last_seen_at,omitempty" db:"last_seen_at"` // last sighting while open (touched every few seconds)
	EndedAt         *time.Time  `json:"ended_at,omitempty" db:"ended_at"`
	DurationSeconds float64     `json:"duration_seconds,omitempty" db:"duration_seconds"`
	PeakConfidence  float64     `json:"peak_confidence" db:"peak_confidence"`
	FrameCount      int         `json:"frame_count" db:"frame_count"`
	ThumbnailKey    *string     `json:"thumbnail_key,omitempty" db:"thumbnail_key"`
	Metadata        interface{} `json:"metadata,omitempty" db:"metadata"`
	CreatedAt       time.Time   `json:"created_at" db:"created_at"`
}

type StatsResult struct {
	Total      int            `json:"total"`
	Critical   int            `json:"critical"`
	ByCategory map[string]int `json:"by_category"`
}
type VehicleSession struct {
	ID                  uuid.UUID  `json:"id"`
	VehicleType         *string    `json:"vehicle_type,omitempty"`
	LicensePlate        string     `json:"license_plate"`
	AuthorizationStatus *string    `json:"authorization_status,omitempty"`
	EntryTime           *time.Time `json:"entry_time,omitempty"`
	ExitTime            *time.Time `json:"exit_time,omitempty"`
	EntryCameraID       *uuid.UUID `json:"entry_camera_id,omitempty"`
	ExitCameraID        *uuid.UUID `json:"exit_camera_id,omitempty"`
	EntryCameraName     *string    `json:"entry_camera_name,omitempty"`
	ExitCameraName      *string    `json:"exit_camera_name,omitempty"`
	EntryImage          *string    `json:"entry_image,omitempty"`
	ExitImage           *string    `json:"exit_image,omitempty"`
	EntryBox            *BBox      `json:"entry_box,omitempty"` // vehicle position in entry_image, % of frame
	ExitBox             *BBox      `json:"exit_box,omitempty"`
	EntryReadBy         *string    `json:"entry_read_by,omitempty"` // operator name when the plate was typed, nil = automatic
	ExitReadBy          *string    `json:"exit_read_by,omitempty"`
	ReviewedBy          *string    `json:"reviewed_by,omitempty"` // prolonged / orphan visit seen by an operator
	ReviewedAt          *time.Time `json:"reviewed_at,omitempty"`
	// How long the vehicle stood in front of the camera: its track's first sighting to its last one.
	// While the track is open (`*_dwell_live` true, the vehicle is still at the camera) this is the count
	// so far, a few seconds behind; once the track has closed it is final. Nil when the track is unknown.
	EntryDwellSeconds *int64 `json:"entry_dwell_seconds,omitempty"`
	EntryDwellLive    bool   `json:"entry_dwell_live,omitempty"`
	ExitDwellSeconds  *int64 `json:"exit_dwell_seconds,omitempty"`
	ExitDwellLive     bool   `json:"exit_dwell_live,omitempty"`
	DurationSeconds   int64  `json:"duration_seconds"`
	Status            string `json:"status"`
}
