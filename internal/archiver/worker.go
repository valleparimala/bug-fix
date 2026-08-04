package archiver

import (
	"context"
	"encoding/base64"
	"encoding/json"
	"errors"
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
	"github.com/jackc/pgx/v5/pgconn"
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
			cameraIDStr, className := parts[1], parts[2]
			metaKey := fmt.Sprintf("session_meta:%s:%s", cameraIDStr, className)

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

			if state.FrameCount < w.minFrames {
				slog.Debug("discarding flicker session", "session", state.SessionID, "frames", state.FrameCount)
				_ = os.RemoveAll(sessionDir)
				w.rdb.Del(ctx, metaKey)
				continue // Exit here, do not hit Postgres or RabbitMQ
			}

			// Calculate the expired session's severity
			severity := classifySeverity([]models.SituationLabel{models.SituationLabel(state.ClassName)})

			// Decide if this session meets the .env severity threshold for S3 video archiving
			shouldArchiveClip := severityPriority(severity) >= getMinArchivePriority()

			inputPattern := filepath.Join(sessionDir, "%04d.jpg")
			localClipPath := filepath.Join(sessionDir, "clip.mp4")

			var clipKeyPtr *string

			files, _ := os.ReadDir(sessionDir)
			if shouldArchiveClip && state.FrameCount >= w.minFrames && len(files) > 0 {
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
	var detectedPlate string
	var plateAuthStatus string = "unknown"
	var dbSessionID uuid.UUID = uuid.Nil
	// ── ALPR LOGIC: Process License Plates & Gate Ledger ──
	camUUID, _ := uuid.Parse(event.CameraID)
	for _, det := range event.Detections {
		if det.LicensePlate != nil && *det.LicensePlate != "" {

			detectedPlate = *det.LicensePlate // <--- 1. PLATE EXTRACTED HERE

			// Process authorization and facility presence
			dbSessionID, plateAuthStatus, _ = w.eventRepo.ProcessLicensePlate(ctx, *det.LicensePlate, det.ClassName, camUUID, det.BBox)
			// Dynamically assign authorization alert label
			// if plateStatus == "authorized" {
			// 	event.Situations = append(event.Situations, models.SituationAuthorizedVehicle)
			// } else {
			// 	event.Situations = append(event.Situations, models.SituationUnauthorizedVehicle)
			// }
		}
	}

	// Filter for major alert situations (ignore standard person/car telemetry)
	var activeSituations []string

	var majorEvents = map[string]bool{
		"car":        true,
		"truck":      true,
		"bus":        true,
		"motorcycle": true,
		// "vehicle":              true,
		// "vehicle_detected":     true,
		// "authorized_vehicle":   true,
		// "unauthorized_vehicle": true,
	}
	for _, sit := range event.Situations {
		if majorEvents[string(sit)] {
			activeSituations = append(activeSituations, string(sit))
		}
	}
	if len(activeSituations) == 0 {
		return nil // Discard silently
	}
	camUUID, err := uuid.Parse(event.CameraID)
	if err != nil {
		return nil // Drop if camera ID is not a valid UUID
	}

	for _, situation := range activeSituations {
		// Define our double keys (Active TTL Key + Shadow Metadata Key)
		//Group Notifications by License Plate, not Track ID! ──
		uniqueIdentifier := "situation"
		if detectedPlate != "" {
			uniqueIdentifier = detectedPlate
		}
		// Redis now tracks the session using the actual License Plate!
		sessionKey := fmt.Sprintf("session:%s:%s:%s", event.CameraID, situation, uniqueIdentifier)
		metaKey := fmt.Sprintf("session_meta:%s:%s:%s", event.CameraID, situation, uniqueIdentifier)

		// Find the master bounding box matching this situation
		var masterDet *models.Detection
		if situation == "crowd" {
			for i := range event.Detections {
				if event.Detections[i].ClassName == "crowd" {
					masterDet = &event.Detections[i]
					break
				}
			}
		} else if situation == "animal" {
			animals := map[string]bool{
				"bird": true, "cat": true, "dog": true, "horse": true, "sheep": true,
				"cow": true, "elephant": true, "bear": true, "zebra": true, "giraffe": true,
			}
			for i := range event.Detections {
				if animals[event.Detections[i].ClassName] {
					masterDet = &event.Detections[i]
					break
				}
			}
		} else if situation == "vehicle" || situation == "car" || situation == "truck" || situation == "bus" || situation == "motorcycle" || situation == "bicycle" {
			vehicles := map[string]bool{
				"car": true, "truck": true, "bus": true, "motorcycle": true, "bicycle": true,
			}
			for i := range event.Detections {
				if vehicles[event.Detections[i].ClassName] {
					masterDet = &event.Detections[i]
					break
				}
			}
		} else if situation == "fire" {
			for i := range event.Detections {
				if event.Detections[i].ClassName == "fire" {
					masterDet = &event.Detections[i]
					break
				}
			}
		} else if situation == "smoke" {
			for i := range event.Detections {
				if event.Detections[i].ClassName == "smoke" {
					masterDet = &event.Detections[i]
					break
				}
			}
		} else if situation == "fight" {
			for i := range event.Detections {
				if event.Detections[i].ClassName == "fight" {
					masterDet = &event.Detections[i]
					break
				}
			}
		} else if situation == "ppe-violation" {
			ppe := map[string]bool{
				"NO-Safety Vest": true, "NO-Mask": true, "NO-Hardhat": true,
			}
			for i := range event.Detections {
				if ppe[event.Detections[i].ClassName] {
					masterDet = &event.Detections[i]
					break
				}
			}
		}

		if masterDet == nil {
			continue // Skip if master bounding box is missing
		}

		// State Machine Transition: Check if session is already active in Redis
		exists, _ := w.rdb.Exists(ctx, sessionKey).Result()
		var state SessionState
		var seqNum int

		if exists == 0 {
			// --- TRANSITION: START ---
			slog.Info("🚨 AI INCIDENT DETECTED (START)", "camera", event.CameraID, "type", situation)

			// REUSE POSTGRES ID IF IT EXISTS, OTHERWISE MAKE A NEW ONE
			assignedID := dbSessionID
			if assignedID == uuid.Nil {
				assignedID = uuid.New()
			}

			state = SessionState{
				SessionID:      assignedID,
				CameraID:       event.CameraID,
				ClassName:      situation,
				StartedAt:      event.Timestamp,
				LastSeenAt:     event.Timestamp,
				FrameCount:     1,
				PeakConfidence: masterDet.Confidence,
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
			if masterDet.Confidence > state.PeakConfidence {
				state.PeakConfidence = masterDet.Confidence
			}
			seqNum = state.FrameCount
		}

		// 5. Update Redis state with a 5-second Grace Window (cooldown)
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

		if state.FrameCount == w.minFrames {
			slog.Info("🚨 INCIDENT VALIDATED (Threshold met)", "session", state.SessionID, "type", situation)
			// Build Metadata JSON with license_plate
			metadataMap := map[string]interface{}{}
			if detectedPlate != "" {
				metadataMap["license_plate"] = detectedPlate
				metadataMap["auth_status"] = plateAuthStatus
			}
			metadataJSON, _ := json.Marshal(metadataMap)
			dbSession := models.EventSession{
				SessionID:      state.SessionID, // Set generated UUID
				CameraID:       camUUID,
				ClassName:      situation,
				Severity:       classifySeverity(event.Situations),
				Status:         "active",
				StartedAt:      unixToTime(state.StartedAt),
				PeakConfidence: state.PeakConfidence,
				FrameCount:     state.FrameCount,
				Metadata:       metadataJSON,
			}

			// Write parent session row to PostgreSQL
			if err := w.eventRepo.CreateSession(ctx, &dbSession); err != nil {
				var pgErr *pgconn.PgError
				if errors.As(err, &pgErr) && pgErr.Code == "23503" {
					slog.Warn("dropping session: camera deleted from database", "camera", event.CameraID)
					return nil // Ack and discard safely
				}
				return fmt.Errorf("create session DB: %w", err)
			}
		}

		// 6. Write Child Frame data to the TimescaleDB Hypertable
		if state.FrameCount >= w.minFrames {
			rawDets, _ := json.Marshal(event.Detections)
			dbFrame := models.DetectionFrame{
				SessionID:     state.SessionID,
				CameraID:      camUUID,
				CapturedAt:    unixToTime(event.Timestamp),
				SequenceNum:   seqNum,
				BBoxX:         float64(masterDet.BBox.X),
				BBoxY:         float64(masterDet.BBox.Y),
				BBoxW:         float64(masterDet.BBox.W),
				BBoxH:         float64(masterDet.BBox.H),
				Confidence:    masterDet.Confidence,
				RawDetections: rawDets,
			}
			if err := w.eventRepo.CreateFrame(ctx, &dbFrame); err != nil {
				errStr := err.Error()
				if strings.Contains(errStr, "23503") || strings.Contains(errStr, "foreign key") {
					slog.Debug("dropping in-flight frame: camera was deleted mid-session", "session", state.SessionID)
				} else {
					slog.Error("failed to write frame to TimescaleDB", "session", state.SessionID, "err", err)
				}
			}
		}
	}

	return nil
}
