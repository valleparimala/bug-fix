package models

import (
	"time"

	"github.com/google/uuid"
)

// type SituationLabel string

// const (
//
//	SituationFight              SituationLabel = "fight"
//	SituationFireSmoke          SituationLabel = "fire_smoke"
//	SituationFall               SituationLabel = "fall"
//	SituationCrowd              SituationLabel = "crowd"
//	SituationLoitering          SituationLabel = "loitering"
//	SituationVehicleIntrusion   SituationLabel = "vehicle_intrusion"
//	SituationPPEViolation       SituationLabel = "ppe_violation"
//	SituationEmployeeRecognized SituationLabel = "employee_recognized"
//	SituationUnknownPerson      SituationLabel = "unknown_person"
//	SituationRestrictedPerson   SituationLabel = "restricted_person"
//	SituationFaceMatchLowConf   SituationLabel = "face_match_low_confidence"
//
// )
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
	ClassName    string  `json:"class_name"`
	Confidence   float64 `json:"confidence"`
	BBox         BBox    `json:"bbox"`
	TrackID      *int    `json:"track_id,omitempty"`
	LicensePlate *string `json:"license_plate,omitempty"`
}

type IdentityDecision struct {
	EmployeeID      *string         `json:"employee_id,omitempty"`
	MatchConfidence *float64        `json:"match_confidence,omitempty"`
	Decision        *SituationLabel `json:"decision,omitempty"`
}

// DetectionEvent is the canonical message published to RabbitMQ after inference.
type DetectionEvent struct {
	EventID    uuid.UUID         `json:"event_id"`
	CameraID   string            `json:"camera_id"`
	Timestamp  float64           `json:"timestamp"`
	FPSActual  *float64          `json:"fps_actual,omitempty"`
	Detections []Detection       `json:"detections"`
	Situations []SituationLabel  `json:"situations"`
	Identity   *IdentityDecision `json:"identity,omitempty"`
	FramePath  *string           `json:"frame_path,omitempty"`
	ClipPath   *string           `json:"clip_path,omitempty"`
	FrameData  string            `json:"frame_data,omitempty"` // receive Base64 bytes
	IsAlert    bool              `json:"is_alert"`
}

// FrameMessage is published by the ingestion service to RabbitMQ.
type FrameMessage struct {
	CameraID  string  `json:"camera_id"`
	Timestamp float64 `json:"timestamp"`
	FrameData []byte  `json:"frame_data"` // JPEG-encoded bytes
	Width     int     `json:"width"`
	Height    int     `json:"height"`
	FrameSeq  int64   `json:"frame_seq"`
}

// --- DB entities ---

type Camera struct {
	ID        uuid.UUID `json:"id" db:"id"`
	Name      string    `json:"name" db:"name"`
	RTSPURL   string    `json:"rtsp_url" db:"rtsp_url"`
	Location  string    `json:"location" db:"location"`
	Status    string    `json:"status" db:"status"`
	FPSTarget int       `json:"fps_target" db:"fps_target"`
	GateRole  string    `json:"gate_role" db:"gate_role"`
	CreatedAt time.Time `json:"created_at" db:"created_at"`
	UpdatedAt time.Time `json:"updated_at" db:"updated_at"`
}

type Zone struct {
	ID        uuid.UUID   `json:"id" db:"id"`
	CameraID  uuid.UUID   `json:"camera_id" db:"camera_id"`
	Name      string      `json:"name" db:"name"`
	Polygon   interface{} `json:"polygon" db:"polygon"` // [][]float64 stored as JSONB
	ZoneType  string      `json:"zone_type" db:"zone_type"`
	CreatedAt time.Time   `json:"created_at" db:"created_at"`
}

type Event struct {
	ID         uuid.UUID      `json:"id" db:"id"`
	CameraID   uuid.UUID      `json:"camera_id" db:"camera_id"`
	EventType  SituationLabel `json:"event_type" db:"event_type"`
	Severity   Severity       `json:"severity" db:"severity"`
	Confidence float64        `json:"confidence" db:"confidence"`
	Status     string         `json:"status" db:"status"`
	FramePath  *string        `json:"frame_path,omitempty" db:"frame_path"`
	ClipPath   *string        `json:"clip_path,omitempty" db:"clip_path"`
	Metadata   interface{}    `json:"metadata,omitempty" db:"metadata"`
	OccurredAt time.Time      `json:"occurred_at" db:"occurred_at"`
	CreatedAt  time.Time      `json:"created_at" db:"created_at"`

	// Joined
	CameraName *string `json:"camera_name,omitempty" db:"camera_name"`
}

type AlertRule struct {
	ID            uuid.UUID   `json:"id" db:"id"`
	Name          string      `json:"name" db:"name"`
	EventTypes    []string    `json:"event_types" db:"event_types"`
	CameraIDs     []uuid.UUID `json:"camera_ids" db:"camera_ids"`
	MinConfidence float64     `json:"min_confidence" db:"min_confidence"`
	CooldownSecs  int         `json:"cooldown_secs" db:"cooldown_secs"`
	Enabled       bool        `json:"enabled" db:"enabled"`
	Actions       interface{} `json:"actions" db:"actions"`
	CreatedAt     time.Time   `json:"created_at" db:"created_at"`
}

type AlertLog struct {
	ID      uuid.UUID `json:"id" db:"id"`
	RuleID  uuid.UUID `json:"rule_id" db:"rule_id"`
	EventID uuid.UUID `json:"event_id" db:"event_id"`
	Status  string    `json:"status" db:"status"`
	SentAt  time.Time `json:"sent_at" db:"sent_at"`
	Error   *string   `json:"error,omitempty" db:"error"`
}

type Clip struct {
	ID          uuid.UUID  `json:"id" db:"id"`
	EventID     *uuid.UUID `json:"event_id,omitempty" db:"event_id"`
	CameraID    uuid.UUID  `json:"camera_id" db:"camera_id"`
	StoragePath string     `json:"storage_path" db:"storage_path"`
	DurationS   *float64   `json:"duration_s,omitempty" db:"duration_s"`
	FileSize    *int64     `json:"file_size,omitempty" db:"file_size"`
	CreatedAt   time.Time  `json:"created_at" db:"created_at"`
	ExpiresAt   *time.Time `json:"expires_at,omitempty" db:"expires_at"`
}

type User struct {
	ID           uuid.UUID `json:"id" db:"id"`
	Username     string    `json:"username" db:"username"`
	Email        string    `json:"email" db:"email"`
	PasswordHash string    `json:"-" db:"password_hash"`
	Role         string    `json:"role" db:"role"`
	Active       bool      `json:"active" db:"active"`
	CreatedAt    time.Time `json:"created_at" db:"created_at"`
}

// StreamHealth is a time-series health snapshot per camera.
type StreamHealth struct {
	ID         uuid.UUID `json:"id" db:"id"`
	CameraID   uuid.UUID `json:"camera_id" db:"camera_id"`
	FPSActual  *float64  `json:"fps_actual,omitempty" db:"fps_actual"`
	Status     string    `json:"status" db:"status"`
	RecordedAt time.Time `json:"recorded_at" db:"recorded_at"`
}

// ── Event Session Models (For Stateful Session Manager) ──────────────────────

type EventSession struct {
	SessionID       uuid.UUID   `json:"session_id" db:"session_id"`
	CameraID        uuid.UUID   `json:"camera_id" db:"camera_id"`
	ClassName       string      `json:"class_name" db:"class_name"`
	Severity        Severity    `json:"severity" db:"severity"`
	Status          string      `json:"status" db:"status"` // active | cooling_down | closed
	StartedAt       time.Time   `json:"started_at" db:"started_at"`
	EndedAt         *time.Time  `json:"ended_at,omitempty" db:"ended_at"`
	DurationSeconds float64     `json:"duration_seconds,omitempty" db:"duration_seconds"`
	PeakConfidence  float64     `json:"peak_confidence" db:"peak_confidence"`
	FrameCount      int         `json:"frame_count" db:"frame_count"`
	ThumbnailKey    *string     `json:"thumbnail_key,omitempty" db:"thumbnail_key"`
	ClipKey         *string     `json:"clip_key,omitempty" db:"clip_key"`
	Metadata        interface{} `json:"metadata,omitempty" db:"metadata"`
	CreatedAt       time.Time   `json:"created_at" db:"created_at"`
}

type DetectionFrame struct {
	FrameID       uuid.UUID   `json:"frame_id" db:"frame_id"`
	SessionID     uuid.UUID   `json:"session_id" db:"session_id"`
	CameraID      uuid.UUID   `json:"camera_id" db:"camera_id"`
	CapturedAt    time.Time   `json:"captured_at" db:"captured_at"`
	SequenceNum   int         `json:"sequence_num" db:"sequence_num"`
	BBoxX         float64     `json:"bbox_x" db:"bbox_x"`
	BBoxY         float64     `json:"bbox_y" db:"bbox_y"`
	BBoxW         float64     `json:"bbox_w" db:"bbox_w"`
	BBoxH         float64     `json:"bbox_h" db:"bbox_h"`
	Confidence    float64     `json:"confidence" db:"confidence"`
	FrameKey      *string     `json:"frame_key,omitempty" db:"frame_key"`
	RawDetections interface{} `json:"raw_detections,omitempty" db:"raw_detections"`
}

type StatsResult struct {
	Total      int            `json:"total"`
	Critical   int            `json:"critical"`
	ByCategory map[string]int `json:"by_category"`
}
type VehicleSession struct {
	ID              uuid.UUID  `json:"id"`
	LicensePlate    string     `json:"license_plate"`
	EntryTime       time.Time  `json:"entry_time"`
	ExitTime        *time.Time `json:"exit_time,omitempty"`
	EntryCameraID   *uuid.UUID `json:"entry_camera_id,omitempty"`
	ExitCameraID    *uuid.UUID `json:"exit_camera_id,omitempty"`
	DurationSeconds int64      `json:"duration_seconds"`
	Status          string     `json:"status"`
}
