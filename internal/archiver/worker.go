package archiver

import (
	"context"
"bytes"
"image/jpeg"
	"encoding/base64"
	"encoding/json"
	"os"
	"path/filepath"

	// "errors"
	"fmt"
	"log/slog"

	// "os"
	// "os/exec"
	// "path/filepath"
	"strings"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	"github.com/hanyaa/sentinel-ai/internal/models"
	platefmt "github.com/hanyaa/sentinel-ai/internal/plate"

	// "github.com/jackc/pgx/v5/pgconn"
	"github.com/redis/go-redis/v9"
)

type Worker struct {
	consumer  *rabbitmq.Consumer
	eventRepo *repository.EventRepo
	queue     string
	rdb       *redis.Client
	minFrames int
	idle      time.Duration // how long a vehicle's incident stays open without an event
}

// lastSeenWriteSeconds is how often, per open track, the archiver writes the last sighting to Postgres
// (event_sessions.last_seen_at). The dashboards poll every 3 s, so a shorter interval would not show.
const lastSeenWriteSeconds = 3.0

// In-Memory Representation of the Session State for Redis

type SessionState struct {
	SessionID      uuid.UUID    `json:"session_id"`
	CameraID       string       `json:"camera_id"`
	ClassName      string       `json:"class_name"`
	StartedAt      float64      `json:"started_at"`
	LastSeenAt     float64      `json:"last_seen_at"`
	DBSeenAt       float64      `json:"db_seen_at"` // LastSeenAt as last written to event_sessions.last_seen_at
	FrameCount     int          `json:"frame_count"`
	PeakConfidence float64      `json:"peak_confidence"`
	SnapshotURL    *string      `json:"snapshot_url"`
	SnapshotBox    *models.BBox `json:"snapshot_box"` // where the vehicle is in the snapshot, % of frame
	HasPlate       bool         `json:"has_plate"`

	// Unconfirmed OCR candidate for the Review Queue.
	OCRCandidate           string  `json:"ocr_candidate,omitempty"`
	OCRCandidateConfidence float64 `json:"ocr_candidate_confidence,omitempty"`
}

func NewWorker(consumer *rabbitmq.Consumer, eventRepo *repository.EventRepo,
	queue string, rdb *redis.Client, minFrames int, idle time.Duration) *Worker {
	if idle <= 0 {
		idle = 15 * time.Second
	}
	return &Worker{
		consumer:  consumer,
		eventRepo: eventRepo,
		queue:     queue,
		rdb:       rdb,
		minFrames: minFrames,
		idle:      idle,
	}
}

func (w *Worker) Run(ctx context.Context) error {
	slog.Info("archiver worker started")

	// Automatically configure Redis to emit expiration events
	if err := w.rdb.ConfigSet(ctx, "notify-keyspace-events", "Ex").Err(); err != nil {
		slog.Error("failed to configure redis keyspace events", "err", err)
	}

	// Start background thread to catch expired event sessions
	go w.listenForExpirations(ctx)
	go w.startProlongedSweeper(ctx)
	go w.startSnapshotCleaner(ctx)

	return w.consumer.Consume(ctx, w.queue, rabbitmq.RoutingKeyEvents, "archiver-worker", 8, w.handle)
}

func (w *Worker) listenForExpirations(ctx context.Context) {
	pubsub := w.rdb.PSubscribe(ctx, "__keyevent@*__:expired")
	defer pubsub.Close()

	ch := pubsub.Channel()
	slog.Info("redis keyspace pattern listener active: waiting for expired events...")

	for {
		select {
		case <-ctx.Done():
			return
		case msg, ok := <-ch:
			if !ok {
				return
			}
			key := msg.Payload
			if !strings.HasPrefix(key, "session:") {
				continue
			}
			parts := strings.Split(key, ":")
			if len(parts) != 3 {
				continue
			}
			cameraIDStr, uniqueIdentifier := parts[1], parts[2]
			metaKey := fmt.Sprintf("session_meta:%s:%s", cameraIDStr, uniqueIdentifier)

			metaJSON, err := w.rdb.Get(ctx, metaKey).Result()
			if err != nil {
				continue // Already closed or cleaned up
			}

			var state SessionState
			if err := json.Unmarshal([]byte(metaJSON), &state); err != nil {
				slog.Error("failed to unmarshal expired session metadata", "err", err)
				continue
			}

			//Discard sessions with insufficient frames
			// if state.FrameCount < w.minFrames {
			// 	slog.Debug("discarding flicker session", "session", state.SessionID, "frames", state.FrameCount)
			// 	w.rdb.Del(ctx, metaKey)
			// 	continue // Exit cleanly, skip Postgres update
			// }

			endedAt := unixToTime(state.LastSeenAt)
			duration := state.LastSeenAt - state.StartedAt
			if duration < 0 {
				duration = 0
			}

			// Clean up shadow metadata key
			w.rdb.Del(ctx, metaKey)

			// Update Postgres to mark session closed
			err = w.eventRepo.UpdateSession(ctx, state.SessionID, endedAt, duration, state.PeakConfidence, state.FrameCount)
			if err != nil {
				slog.Error("failed to close expired session in database", "session", state.SessionID, "err", err)
				continue
			}

			slog.Info("AI INCIDENT CLOSED", "session_id", state.SessionID, "type", state.ClassName, "duration_s", duration, "frames", state.FrameCount)
		}
	}
}

func (w *Worker) handle(ctx context.Context, body []byte) error {
	var event models.DetectionEvent
	if err := json.Unmarshal(body, &event); err != nil {
		return fmt.Errorf("unmarshal event: %w", err)
	}
	camUUID, err := uuid.Parse(event.CameraID)
	if err != nil {
		return nil // Drop if camera ID is invalid
	}

	for _, det := range event.Detections {

		if !isVehicleClass(det.ClassName) {
			continue //
		}

		// 1 RESOLVE STABLE IDENTITY ──
		var uniqueIdentifier string
		if det.StableVehicleID != nil && *det.StableVehicleID != "" {
			uniqueIdentifier = fmt.Sprintf("stable_%s", *det.StableVehicleID)
		} else if det.TrackID != nil {
			uniqueIdentifier = fmt.Sprintf("track_%d", *det.TrackID)
		} else {
			continue // Drop invalid detections with no identifier
		}

		sessionKey := fmt.Sprintf("session:%s:%s", event.CameraID, uniqueIdentifier)
		metaKey := fmt.Sprintf("session_meta:%s:%s", event.CameraID, uniqueIdentifier)

		// 2(Race Prevention) ──
		wasNew, err := w.rdb.SetNX(ctx, sessionKey, "", w.idle).Result()
		if err != nil {
			slog.Error("redis setnx failed", "err", err)
			continue
		}
		if !wasNew {
			w.rdb.Expire(ctx, sessionKey, w.idle) // Refresh sliding window
		}

		//3. STATE MACHINE & SNAPSHOT ──
		var state SessionState

		if wasNew {

			var trueStartTime float64
			if det.FirstSeen != nil {
				trueStartTime = *det.FirstSeen
			} else {
				trueStartTime = event.Timestamp
			}

			slog.Info("AI INCIDENT DETECTED (START)", "camera", event.CameraID, "id", uniqueIdentifier)
			state = SessionState{
				SessionID:      uuid.New(),
				CameraID:       event.CameraID,
				ClassName:      det.ClassName,
				StartedAt:      trueStartTime,
				LastSeenAt:     event.Timestamp,
				FrameCount:     1,
				PeakConfidence: det.Confidence,
			}
		} else {
			// Fetch existing state from Redis
			metaJSON, err := w.rdb.Get(ctx, metaKey).Result()
			if err != nil {
				continue
			}
			if err := json.Unmarshal([]byte(metaJSON), &state); err != nil {
				continue
			}

			state.FrameCount++
			state.LastSeenAt = event.Timestamp
			state.ClassName = det.ClassName
			// Let the dashboard count the time at the gate while the track is open: one small write every
			// few seconds per track, not one per frame.
			if event.Timestamp-state.DBSeenAt >= lastSeenWriteSeconds {
				if err := w.eventRepo.TouchSession(ctx, state.SessionID, unixToTime(event.Timestamp)); err != nil {
					slog.Warn("failed to record last sighting", "session", state.SessionID, "err", err)
				} else {
					state.DBSeenAt = event.Timestamp
				}
			}
		}
		// Only a read that fits an Indian plate counts: garbage text neither picks the snapshot nor opens a session.
		var plateStr string
		if det.LicensePlate != nil && *det.LicensePlate != "" {
			if norm, ok := platefmt.Normalize(*det.LicensePlate); ok {
				plateStr = norm
			} else {
				slog.Debug("plate rejected: not an Indian plate format", "plate", *det.LicensePlate, "camera", event.CameraID)
			}
		}
		hasPlate := plateStr != ""

		// Preserve the best unconfirmed OCR result for operator review.
		candidate := strings.TrimSpace(det.OCRCandidate)
		candidateConfidence := det.OCRCandidateConfidence

		if !hasPlate && !state.HasPlate &&
			candidate != "" &&
			candidateConfidence > 0 &&
			candidateConfidence <= 1 &&
			(state.OCRCandidate == "" ||
				candidateConfidence > state.OCRCandidateConfidence) {

			state.OCRCandidate = candidate
			state.OCRCandidateConfidence = candidateConfidence
		}
		// Which frame becomes the snapshot (the file is rewritten in place, so this decides what the
		// dashboard shows): the first frame, then better detector confidence while no plate has been
		// read, then the first frame with a plate. That frame is the one the OCR locked on, so the plate
		// is legible in it; a later, closer frame with higher detector confidence (often cut off or
		// blurred by motion) no longer replaces it.
		shouldSave := wasNew ||
			(hasPlate && !state.HasPlate) ||
			(!hasPlate && !state.HasPlate && det.Confidence > state.PeakConfidence)
		if shouldSave {
			state.PeakConfidence = det.Confidence
			state.ClassName = det.ClassName

			if event.FrameData != "" {
				if imgBytes, decErr := base64.StdEncoding.DecodeString(event.FrameData); decErr == nil {
					_ = os.MkdirAll("/media/snapshots", 0755)
					fileName := fmt.Sprintf("/media/snapshots/%s_%s.jpg", event.CameraID, uniqueIdentifier)
					if err := os.WriteFile(fileName, imgBytes, 0644); err == nil {
						state.SnapshotURL = &fileName
						state.HasPlate = hasPlate
						box := det.BBox
						state.SnapshotBox = &box
					} else {
						slog.Error("failed to write snapshot", "err", err)
					}
				}
			}
		} else {

			if det.Confidence > state.PeakConfidence {
				state.PeakConfidence = det.Confidence
			}
		}
		// ── 4. ALPR LOGIC: Process License Plates & Gate Ledger ──
		var authStatus string = "unknown"
		var vehicleSessionID uuid.UUID
		var gateRole string
		eventTimestamp := unixToTime(event.Timestamp)

		// if det.LicensePlate == nil || *det.LicensePlate == "" {
		// 	slog.Warn("Received vehicle detection with NO LICENSE PLATE", "camera", event.CameraID, "track", uniqueIdentifier)
		// } else {
		// 	slog.Info("Received vehicle with plate", "plate", *det.LicensePlate)
		// }

		if plateStr != "" {
			var err error

			// PASS state.SnapshotURL! It exists safely whether this is Frame 1 or Frame 50!
			vehicleSessionID, gateRole, err = w.eventRepo.ProcessLicensePlate(ctx, plateStr, det.ClassName, camUUID, eventTimestamp, unixToTime(state.StartedAt), state.SnapshotURL, state.SnapshotBox, state.SessionID)

			if err != nil {
				slog.Error("DB Error processing plate", "plate", plateStr, "err", err)
			} else if vehicleSessionID != uuid.Nil {
				authStatus = "authorized"
			}
		}

		// Save updated state back to Redis (1 Hour TTL)
		stateJSON, _ := json.Marshal(state)
		w.rdb.Set(ctx, metaKey, stateJSON, 1*time.Hour)

		if wasNew {
			metadataMap := map[string]interface{}{}

			if state.SnapshotBox != nil {
				metadataMap["snapshot_box"] = state.SnapshotBox
			}

			// Store unconfirmed OCR results for the Review Queue.
			if plateStr == "" && state.OCRCandidate != "" {
				metadataMap["ocr_candidate"] = state.OCRCandidate
				metadataMap["ocr_candidate_confidence"] = state.OCRCandidateConfidence
			}

			if plateStr != "" {
				metadataMap["license_plate"] = plateStr
				metadataMap["auth_status"] = authStatus
				metadataMap["gate_role"] = gateRole
				if vehicleSessionID != uuid.Nil {
					metadataMap["vehicle_session_id"] = vehicleSessionID.String()
				}
			}
			metadataJSON, _ := json.Marshal(metadataMap)
			lastSeen := unixToTime(state.LastSeenAt)
			state.DBSeenAt = state.LastSeenAt

			dbSession := models.EventSession{
				SessionID:      state.SessionID,
				CameraID:       camUUID,
				ClassName:      state.ClassName,
				Severity:       classifySeverity([]models.SituationLabel{models.SituationLabel(state.ClassName)}),
				Status:         "active",
				StartedAt:      unixToTime(state.StartedAt),
				LastSeenAt:     &lastSeen,
				PeakConfidence: state.PeakConfidence,
				FrameCount:     1,
				ThumbnailKey:   state.SnapshotURL, // Attach image to AI Event
				Metadata:       metadataJSON,
			}

			if err := w.eventRepo.CreateSession(ctx, &dbSession); err != nil {
				slog.Error("create session DB failed", "err", err)
			}
		} else if !wasNew && plateStr != "" {
			_ = w.eventRepo.UpdateSessionMetadata(
				ctx,
				state.SessionID,
				plateStr,
				authStatus,
				vehicleSessionID,
				state.SnapshotBox,
			)
		} else if !wasNew && !state.HasPlate && state.OCRCandidate != "" {
			// Persist unconfirmed OCR candidate in the existing event.
			if err := w.eventRepo.UpdateOCRCandidate(
				ctx,
				state.SessionID,
				state.OCRCandidate,
				state.OCRCandidateConfidence,
			); err != nil {
				slog.Warn(
					"failed to update OCR candidate",
					"session", state.SessionID,
					"err", err,
				)
			}
		}
	}
	return nil
}

// snapshotDir is fixed: the archiver, nginx and the frontend all point at it.
const snapshotDir = "/media/snapshots"

func writeSnapshotAtomic(fileName string, imgBytes []byte) error {
    if len(imgBytes) == 0 {
        return fmt.Errorf("snapshot image data is empty")
    }

    // Validate the JPEG before publishing it.
    if _, err := jpeg.Decode(bytes.NewReader(imgBytes)); err != nil {
        return fmt.Errorf("invalid snapshot JPEG: %w", err)
    }

    dir := filepath.Dir(fileName)

    if err := os.MkdirAll(dir, 0755); err != nil {
        return fmt.Errorf("create snapshot directory: %w", err)
    }

    // Create the temporary file in the same filesystem.
    tmp, err := os.CreateTemp(dir, ".snapshot-*.tmp")
    if err != nil {
        return fmt.Errorf("create temporary snapshot: %w", err)
    }

    tmpName := tmp.Name()

    defer os.Remove(tmpName)
    defer tmp.Close()

    if err := tmp.Chmod(0644); err != nil {
        return fmt.Errorf("set snapshot permissions: %w", err)
    }

    if _, err := tmp.Write(imgBytes); err != nil {
        return fmt.Errorf("write temporary snapshot: %w", err)
    }

    if err := tmp.Sync(); err != nil {
        return fmt.Errorf("sync temporary snapshot: %w", err)
    }

    if err := tmp.Close(); err != nil {
        return fmt.Errorf("close temporary snapshot: %w", err)
    }

    // Publish only the complete JPEG.
    if err := os.Rename(tmpName, fileName); err != nil {
        return fmt.Errorf("publish snapshot: %w", err)
    }

    return nil
}


func writeSnapshotAtomic(fileName string, imgBytes []byte) error {
    if len(imgBytes) == 0 {
        return fmt.Errorf("snapshot image data is empty")
    }

    // Validate the JPEG before publishing it.
    if _, err := jpeg.Decode(bytes.NewReader(imgBytes)); err != nil {
        return fmt.Errorf("invalid snapshot JPEG: %w", err)
    }

    dir := filepath.Dir(fileName)

    if err := os.MkdirAll(dir, 0755); err != nil {
        return fmt.Errorf("create snapshot directory: %w", err)
    }

    // Create the temporary file in the same filesystem.
    tmp, err := os.CreateTemp(dir, ".snapshot-*.tmp")
    if err != nil {
        return fmt.Errorf("create temporary snapshot: %w", err)
    }

    tmpName := tmp.Name()

    defer os.Remove(tmpName)
    defer tmp.Close()

    if err := tmp.Chmod(0644); err != nil {
        return fmt.Errorf("set snapshot permissions: %w", err)
    }

    if _, err := tmp.Write(imgBytes); err != nil {
        return fmt.Errorf("write temporary snapshot: %w", err)
    }

    if err := tmp.Sync(); err != nil {
        return fmt.Errorf("sync temporary snapshot: %w", err)
    }

    if err := tmp.Close(); err != nil {
        return fmt.Errorf("close temporary snapshot: %w", err)
    }

    // Publish only the complete JPEG.
    if err := os.Rename(tmpName, fileName); err != nil {
        return fmt.Errorf("publish snapshot: %w", err)
    }

    return nil
}


// startSnapshotCleaner deletes snapshot files older than the configured
// retention, once at startup and then on every cleanup interval.
func (w *Worker) startSnapshotCleaner(ctx context.Context) {
	cfg := config.Load()
	if cfg.SnapshotRetentionDays <= 0 {
		slog.Info("snapshot cleanup disabled", "retention_days", cfg.SnapshotRetentionDays)
		return
	}
	retention := time.Duration(cfg.SnapshotRetentionDays) * 24 * time.Hour
	interval := time.Duration(cfg.SnapshotCleanupIntervalHours) * time.Hour
	if interval <= 0 {
		interval = 24 * time.Hour
	}

	clean := func() {
		entries, err := os.ReadDir(snapshotDir)
		if err != nil {
			if !os.IsNotExist(err) {
				slog.Error("snapshot cleanup: read dir failed", "err", err)
			}
			return
		}
		cutoff := time.Now().Add(-retention)
		deleted := 0
		for _, e := range entries {
			if e.IsDir() {
				continue
			}
			info, err := e.Info()
			if err != nil || !info.ModTime().Before(cutoff) {
				continue
			}
			if err := os.Remove(filepath.Join(snapshotDir, e.Name())); err != nil {
				slog.Error("snapshot cleanup: remove failed", "file", e.Name(), "err", err)
				continue
			}
			deleted++
		}
		if deleted > 0 {
			slog.Info("deleted expired snapshots", "count", deleted, "retention_days", cfg.SnapshotRetentionDays)
		}
	}

	clean()
	ticker := time.NewTicker(interval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			clean()
		}
	}
}

func (w *Worker) startProlongedSweeper(ctx context.Context) {
	cfg := config.Load()
	sweepInterval := time.Duration(cfg.SweepIntervalHours) * time.Hour
	prolongedAfter := time.Duration(cfg.ProlongedAfterHours) * time.Hour

	sweep := func() {
		n, err := w.eventRepo.SweepProlongedSessions(ctx, prolongedAfter)
		if err != nil {
			slog.Error("failed to sweep prolonged sessions", "err", err)
			return
		}
		if n > 0 {
			slog.Info("swept prolonged vehicles", "count", n, "threshold_hours", cfg.ProlongedAfterHours)
		}
	}
	sweep()
	ticker := time.NewTicker(sweepInterval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			sweep()
		}
	}
}
