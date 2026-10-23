package archiver

import (
	"context"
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

	// "github.com/jackc/pgx/v5/pgconn"
	"github.com/redis/go-redis/v9"
)

type Worker struct {
	consumer  *rabbitmq.Consumer
	eventRepo *repository.EventRepo
	// minio     *minioclient.Client
	queue     string
	rdb       *redis.Client
	minFrames int
}

// In-Memory Representation of the Session State for Redis
type SessionState struct {
	SessionID      uuid.UUID `json:"session_id"`
	CameraID       string    `json:"camera_id"`
	ClassName      string    `json:"class_name"`
	StartedAt      float64   `json:"started_at"`
	LastSeenAt     float64   `json:"last_seen_at"`
	FrameCount     int       `json:"frame_count"`
	PeakConfidence float64   `json:"peak_confidence"`
	SnapshotURL    *string   `json:"snapshot_url"`
	HasPlate       bool      `json:"has_plate"`
}

func NewWorker(consumer *rabbitmq.Consumer, eventRepo *repository.EventRepo,
	 queue string, rdb *redis.Client, minFrames int) *Worker {
	return &Worker{
		consumer:  consumer,
		eventRepo: eventRepo,
		queue:     queue,
		rdb:       rdb,
		minFrames: minFrames,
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
			err = w.eventRepo.UpdateSession(ctx, state.SessionID, endedAt, duration, state.PeakConfidence, state.FrameCount, nil)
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

		isVehicle := det.ClassName == "car" || det.ClassName == "suv" || det.ClassName == "van" ||
			det.ClassName == "bus" || det.ClassName == "motorcycle" || det.ClassName == "truck" ||
			det.ClassName == "pickup_truck" || det.ClassName == "heavy_truck" || det.ClassName == "auto_rickshaw" ||
			det.ClassName == "ambulance" || det.ClassName == "fire_truck"

		if !isVehicle {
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
		wasNew, err := w.rdb.SetNX(ctx, sessionKey, "", 15*time.Second).Result()
		if err != nil {
			slog.Error("redis setnx failed", "err", err)
			continue
		}
		if !wasNew {
			w.rdb.Expire(ctx, sessionKey, 15*time.Second) // Refresh sliding window
		}

		//3. STATE MACHINE & MINIO UPLOAD ──
		var state SessionState
		var seqNum int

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
			seqNum = 1
		} else {
			// Fetch existing state from Redis
			metaJSON, err := w.rdb.Get(ctx, metaKey).Result()
			if err != nil { continue }
			if err := json.Unmarshal([]byte(metaJSON), &state); err != nil { continue }

			state.FrameCount++
			state.LastSeenAt = event.Timestamp
			state.ClassName = det.ClassName
			seqNum = state.FrameCount
		}
		hasPlate := det.LicensePlate != nil && *det.LicensePlate != ""
		shouldSave := wasNew || 
              (hasPlate && !state.HasPlate) || 
              (hasPlate == state.HasPlate && det.Confidence > state.PeakConfidence)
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
					} else {
						slog.Error("failed to write snapshot", "err", err)
					}
				}
			}
		}else {
    
			if det.Confidence > state.PeakConfidence {
				state.PeakConfidence = det.Confidence
			}
		}
		// ── 4. ALPR LOGIC: Process License Plates & Gate Ledger ──
		var plateStr string
		var authStatus string = "unknown"
		var vehicleSessionID uuid.UUID
		var gateRole string
		eventTimestamp := unixToTime(event.Timestamp)

		// if det.LicensePlate == nil || *det.LicensePlate == "" {
		// 	slog.Warn("Received vehicle detection with NO LICENSE PLATE", "camera", event.CameraID, "track", uniqueIdentifier)
		// } else {
		// 	slog.Info("Received vehicle with plate", "plate", *det.LicensePlate)
		// }


		if det.LicensePlate != nil && *det.LicensePlate != "" {
			plateStr = *det.LicensePlate
			var err error

			// PASS state.SnapshotURL! It exists safely whether this is Frame 1 or Frame 50!
			vehicleSessionID, gateRole, err = w.eventRepo.ProcessLicensePlate(ctx, plateStr, det.ClassName, camUUID, eventTimestamp, state.SnapshotURL)

			if err != nil {
				slog.Error("DB Error processing plate", "plate", plateStr, "err", err)
			} else if vehicleSessionID != uuid.Nil{
				authStatus = "authorized"
			}
		}

		// Save updated state back to Redis (1 Hour TTL)
		stateJSON, _ := json.Marshal(state)
		w.rdb.Set(ctx, metaKey, stateJSON, 1*time.Hour)

		if wasNew {
			metadataMap := map[string]interface{}{}
			if plateStr != "" {
				metadataMap["license_plate"] = plateStr
				metadataMap["auth_status"] = authStatus
				metadataMap["gate_role"] = gateRole
				if vehicleSessionID != uuid.Nil {
					metadataMap["vehicle_session_id"] = vehicleSessionID.String()
				}
			}
			metadataJSON, _ := json.Marshal(metadataMap)

			dbSession := models.EventSession{
				SessionID:      state.SessionID,
				CameraID:       camUUID,
				ClassName:      state.ClassName,
				Severity:       models.SeverityWarning,
				Status:         "active",
				StartedAt:      unixToTime(state.StartedAt),
				PeakConfidence: state.PeakConfidence,
				FrameCount:     1,
				ThumbnailKey:   state.SnapshotURL, // Attach image to AI Event
				ClipKey:        state.SnapshotURL,
				Metadata:       metadataJSON,
			}

			if err := w.eventRepo.CreateSession(ctx, &dbSession); err != nil {
				slog.Error("create session DB failed", "err", err)
			}
		} else if !wasNew && plateStr != "" {
			_ = w.eventRepo.UpdateSessionMetadata(ctx, state.SessionID, plateStr, authStatus, vehicleSessionID)
		}

		// 6. TIME-SERIES HYPERTABLE INSERT ──
		rawDets, _ := json.Marshal(event.Detections)
		dbFrame := models.DetectionFrame{
			SessionID:     state.SessionID,
			CameraID:      camUUID,
			CapturedAt:    eventTimestamp,
			SequenceNum:   seqNum,
			BBoxX:         float64(det.BBox.X),
			BBoxY:         float64(det.BBox.Y),
			BBoxW:         float64(det.BBox.W),
			BBoxH:         float64(det.BBox.H),
			Confidence:    det.Confidence,
			RawDetections: rawDets,
		}
		_ = w.eventRepo.CreateFrame(ctx, &dbFrame)
	}
	return nil
}

// snapshotDir is fixed: the archiver, nginx and the frontend all point at it.
const snapshotDir = "/media/snapshots"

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