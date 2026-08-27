package archiver

import (
	"context"
	"encoding/base64"
	"encoding/json"

	// "errors"
	"fmt"
	"log/slog"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	"github.com/hanyaa/sentinel-ai/internal/models"
	minioclient "github.com/hanyaa/sentinel-ai/internal/storage/minio"

	// "github.com/jackc/pgx/v5/pgconn"
	"github.com/redis/go-redis/v9"
)

type Worker struct {
	consumer  *rabbitmq.Consumer
	eventRepo *repository.EventRepo
	minio     *minioclient.Client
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
}

func NewWorker(consumer *rabbitmq.Consumer, eventRepo *repository.EventRepo,
	minio *minioclient.Client, queue string, rdb *redis.Client, minFrames int) *Worker {
	return &Worker{
		consumer:  consumer,
		eventRepo: eventRepo,
		minio:     minio,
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

	return w.consumer.Consume(ctx, w.queue, rabbitmq.RoutingKeyEvents, "archiver-worker", 8, w.handle)
}

func (w *Worker) listenForExpirations(ctx context.Context) {
	// Subscribe safely across all database indexes to prevent missed channels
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
			// Expiry payload is the key name (e.g., "session:camID:crowd")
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

			// Fetch the shadow metadata (still alive!)
			metaJSON, err := w.rdb.Get(ctx, metaKey).Result()
			if err != nil {
				continue // Already closed or deleted
			}

			var state SessionState
			if err := json.Unmarshal([]byte(metaJSON), &state); err != nil {
				slog.Error("failed to unmarshal expired session metadata", "err", err)
				continue
			}

			endedAt := unixToTime(state.LastSeenAt)
			duration := state.LastSeenAt - state.StartedAt
			if duration < 0 {
				duration = 0
			}

			// Compile the MP4 Video Clip via FFmpeg ───
			sessionDir := fmt.Sprintf("/tmp/sessions/%s", state.SessionID.String())

			// if state.FrameCount < w.minFrames {
			// 	slog.Debug("discarding flicker session", "session", state.SessionID, "frames", state.FrameCount)
			// 	_ = os.RemoveAll(sessionDir)
			// 	w.rdb.Del(ctx, metaKey)
			// 	continue // Exit here, do not hit Postgres or RabbitMQ
			// }

			// Calculate the expired session's severity
			severity := classifySeverity([]models.SituationLabel{models.SituationLabel(state.ClassName)})

			// Decide if this session meets the .env severity threshold for S3 video archiving
			shouldArchiveClip := severityPriority(severity) >= getMinArchivePriority()

			inputPattern := filepath.Join(sessionDir, "%04d.jpg")
			localClipPath := filepath.Join(sessionDir, "clip.mp4")

			var clipKeyPtr *string

			files, _ := os.ReadDir(sessionDir)
			if shouldArchiveClip && state.FrameCount >= 1 && len(files) > 0 {
				// Command: ffmpeg -y -framerate 5 -i /tmp/sessions/ID/%04d.jpg -c:v libx264 -pix_fmt yuv420p /tmp/sessions/ID/clip.mp4
				cmd := exec.CommandContext(ctx, "ffmpeg", "-y", "-framerate", "5", "-i", inputPattern, "-c:v", "libx264", "-pix_fmt", "yuv420p", localClipPath)
				if output, err := cmd.CombinedOutput(); err != nil {
					slog.Error("ffmpeg compilation failed", "session", state.SessionID, "err", err, "output", string(output))
				} else {
					slog.Info("ffmpeg video compilation succeeded", "session", state.SessionID)

					// Open compiled video file
					file, err := os.Open(localClipPath)
					if err == nil {
						defer file.Close()
						fileInfo, _ := file.Stat()

						// Upload the MP4 video to MinIO clips bucket
						minioURL, uploadErr := w.minio.UploadClip(ctx, state.SessionID.String(), cameraIDStr, file, fileInfo.Size())
						if uploadErr == nil {
							slog.Info("📹 VIDEO CLIP GENERATED & SAVED", "url", minioURL)
							clipKeyPtr = &minioURL
						} else {
							slog.Error("failed to upload compiled clip to MinIO", "session", state.SessionID, "err", uploadErr)
						}
					}
				}
			}

			// Clean up local temp directory to protect disk space
			_ = os.RemoveAll(sessionDir)
			w.rdb.Del(ctx, metaKey)

			// Update Postgres atomically (Single SQL Execution is highly resilient)
			err = w.eventRepo.UpdateSession(ctx, state.SessionID, endedAt, duration, state.PeakConfidence, state.FrameCount, clipKeyPtr)
			if err != nil {
				slog.Error("failed to close expired session in database", "session", state.SessionID, "err", err)
				continue
			}

			slog.Info("🚨 AI INCIDENT CLOSED & ARCHIVED", "session_id", state.SessionID, "type", state.ClassName, "duration_seconds", duration, "frames", state.FrameCount)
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
	// _ = w.eventRepo.EnsureCameraExists(ctx, camUUID)
	// ── LOOP OVER INDIVIDUAL DETECTIONS
	for _, det := range event.Detections {

		isVehicle := det.ClassName == "car" || det.ClassName == "truck" || det.ClassName == "bus" || det.ClassName == "motorcycle"
		if !isVehicle || det.TrackID == nil {
			continue // Skip non-vehicles or objects without a tracker ID
		}

		// ── 1. ALPR LOGIC: Process License Plates & Gate Ledger
		var plateStr string
		var authStatus string = "unknown"
		var vehicleSessionID uuid.UUID
		var gateRole string
		eventTimestamp := unixToTime(event.Timestamp)
		if det.LicensePlate != nil && *det.LicensePlate != "" {
			plateStr = *det.LicensePlate
			var err error
			vehicleSessionID, gateRole, err = w.eventRepo.ProcessLicensePlate(ctx, plateStr, det.ClassName, camUUID, eventTimestamp)
			if err != nil {
				slog.Error("DB Error processing plate", "plate", plateStr, "err", err)
			} else {
				authStatus = "authorized"
			}
		}

		//  Remove ClassName from the Redis Key!
		// If the AI flips from "car" to "bus", the key stays "track_12". No more duplicates!
		uniqueIdentifier := fmt.Sprintf("track_%d", *det.TrackID)
		// 4-part key: session:CAM1:car:track_12
		sessionKey := fmt.Sprintf("session:%s:%s", event.CameraID, uniqueIdentifier)
		metaKey := fmt.Sprintf("session_meta:%s:%s", event.CameraID, uniqueIdentifier)

		// State Machine Transition
		exists, _ := w.rdb.Exists(ctx, sessionKey).Result()
		var state SessionState
		var seqNum int

		if exists == 0 {
			// --- TRANSITION: START ---
			slog.Info("🚨 AI INCIDENT DETECTED (START)", "camera", event.CameraID, "track", uniqueIdentifier)

			state = SessionState{
				// Always generate a fresh UUID for video clips so Postgres never crashes!
				SessionID:      uuid.New(),
				CameraID:       event.CameraID,
				ClassName:      det.ClassName,
				StartedAt:      event.Timestamp,
				LastSeenAt:     event.Timestamp,
				FrameCount:     1,
				PeakConfidence: det.Confidence,
			}
			seqNum = 1

		} else {
			// --- TRANSITION: UPDATE ---
			metaJSON, err := w.rdb.Get(ctx, metaKey).Result()
			if err != nil {
				continue // Metadata missing (race condition/corruption), ignore
			}

			if err := json.Unmarshal([]byte(metaJSON), &state); err != nil {
				continue
			}

			// Update state values
			state.FrameCount++
			state.LastSeenAt = event.Timestamp
			if det.Confidence > state.PeakConfidence {
				state.PeakConfidence = det.Confidence
			}
			// Update ClassName dynamically if the AI changed its mind from Car to Bus!
			state.ClassName = det.ClassName
			seqNum = state.FrameCount
		}

		// Update Redis timers (15 seconds for Gate Hysteresis)
		stateJSON, _ := json.Marshal(state)
		w.rdb.Set(ctx, metaKey, stateJSON, 1*time.Hour) // Shadow metadata lives for 1 hour
		w.rdb.Set(ctx, sessionKey, "", 15*time.Second)  // Active indicator lives for 15 seconds

		// Write frame JPEG to local disk buffer for FFmpeg ───
		sessionDir := fmt.Sprintf("/tmp/sessions/%s", state.SessionID.String())
		_ = os.MkdirAll(sessionDir, 0755)
		framePath := fmt.Sprintf("%s/%04d.jpg", sessionDir, seqNum)

		// Properly translate the Base64 text string back into real image pixels
		imgBytes, err := base64.StdEncoding.DecodeString(event.FrameData)
		if err == nil {
			_ = os.WriteFile(framePath, imgBytes, 0644) // Writes actual image binary
		} else {
			slog.Error("Failed to decode base64 image from YOLO", "err", err)
		}

		// ── 4. DATABASE SYNC (CREATE OR UPDATE EVENT METADATA) ──
		if state.FrameCount == 1 {
			// slog.Info("🚨 INCIDENT VALIDATED (Threshold met)", "session", state.SessionID, "type", situation)

			// Build Metadata JSON with license_plate
			metadataMap := map[string]interface{}{}
			if plateStr != "" {
				metadataMap["license_plate"] = plateStr
				metadataMap["auth_status"] = authStatus
				metadataMap["gate_role"] = gateRole
				if vehicleSessionID != uuid.Nil {
					metadataMap["vehicle_session_id"] = vehicleSessionID.String() // CROSS-TABLE LINK!
				}
			}
			metadataJSON, _ := json.Marshal(metadataMap)

			dbSession := models.EventSession{
				SessionID:      state.SessionID,
				CameraID:       camUUID,
				ClassName:      state.ClassName,
				Severity:       models.SeverityWarning,
				Status:         "active",
				StartedAt:      eventTimestamp,
				PeakConfidence: state.PeakConfidence,
				FrameCount:     state.FrameCount,
				Metadata:       metadataJSON,
			}

			// Insert Row
			if err := w.eventRepo.CreateSession(ctx, &dbSession); err != nil {
				slog.Error("create session DB failed", "err", err)
			}

		} else if state.FrameCount > 1 && plateStr != "" {
			// If we found/improved the plate on Frame 10, UPDATE the existing row's metadata!
			_ = w.eventRepo.UpdateSessionMetadata(ctx, state.SessionID, plateStr, authStatus, vehicleSessionID)
		}

		// 5. Write Child Frame data to the TimescaleDB Hypertable
		if state.FrameCount >= 1 {
			rawDets, _ := json.Marshal(event.Detections)
			dbFrame := models.DetectionFrame{
				SessionID:     state.SessionID,
				CameraID:      camUUID,
				CapturedAt:    unixToTime(event.Timestamp),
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
		// }
	}
	return nil
}
