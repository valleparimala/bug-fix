# 2.8 Archiver Service Architecture

This document details the configuration, temporal frame buffering, false-positive filtering, database transactional mapping, and FFmpeg video compilation pipelines implemented within the Go Archiver Service (`cmd/archiver`).

---

## 1. Architectural Role of the Archiver

The Archiver is a stateful background worker that processes ongoing alerts and manages long-term storage. 

Unlike stateless endpoints, the Archiver must coordinate data across multiple storage systems. It consumes real-time classification events from the message broker, manages active session durations via Redis, writes transaction metadata to PostgreSQL, logs frame histories in TimescaleDB, and compiles local JPEG buffers into compressed MP4 video clips for S3 object storage.

```
                     [ RabbitMQ: events.detection ]
                                   │
                                   ▼
                       ┌───────────────────────┐
                       │    Archiver Worker    │
                       └───────────┬───────────┘
                                   │ (Decodes Base64 Frame)
                                   ▼
                       ┌───────────────────────┐
                       │   Local Disk Cache    │
                       │   /tmp/sessions/{id}  │
                       └───────────┬───────────┘
                                   │
                    ┌──────────────┴──────────────┐
                    ▼ (On Validation)             ▼ (On Redis Key Expiry)
         ┌─────────────────────┐       ┌─────────────────────┐
         │ PostgreSQL Session  │       │  FFmpeg Compilation │
         │   (Status: Active)  │       │  (H.264 MP4 Engine) │
         └──────────┬──────────┘       └──────────┬──────────┘
                    │                             │
                    ▼                             ▼
         ┌─────────────────────┐       ┌─────────────────────┐
         │   TimescaleDB       │       │    MinIO Bucket     │
         │ (detection_frames)  │       │   (sentinel-clips)  │
         └─────────────────────┘       └──────────┬──────────┘
                                                  │ (Atomic Link Sync)
                                                  ▼
                                       ┌─────────────────────┐
                                       │  PostgreSQL Session │
                                       │   (Status: Closed)  │
                                       └─────────────────────┘
```

---

## 2. In-Memory Buffering & Base64 Decoding

When the YOLO worker identifies an active situation, it embeds the raw, downsampled JPEG frame bytes inside the message payload (`event.FrameData`) as a **base64-encoded ASCII text string**.

Upon consumption, the Archiver processes the payload as follows:
1. **Directory Generation:** If a session is new, a target directory is generated on the local host drive: `/tmp/sessions/{session_uuid}/`.
2. **Base64 Decoding:** The Go handler decodes the Base64 text string back into standard binary JPEG image bytes.
3. **Sequence Buffering:** The binary image is saved sequentially to disk, mapped to its current sequence index:
   ```go
   framePath := fmt.Sprintf("%s/%04d.jpg", sessionDir, seqNum)
   _ = os.WriteFile(framePath, imgBytes, 0644)
   ```

---

## 3. False-Positive (De-Flicker) Filtering

To protect database and object storage integrity from video noise (e.g., a bird flying past, headlights, or transient model misclassifications), the service applies a **flicker control filter**.

```
                       (Redis Expiry Intercept)
                                  │
                                  ▼
                     [ Read Total Session Frames ]
                                  │
               ┌──────────────────┴──────────────────┐
               ▼ (Frames < MIN_EVENT_FRAMES)         ▼ (Frames >= MIN_EVENT_FRAMES)
        [ False Positive Triggered ]          [ Valid Incident Confirmed ]
               │                                     │
               ▼                                     ▼
     (Discard Buffer from Disk)             (Compile MP4 & Sync DB)
     (Skip DB / MinIO Writes)               (Status Set to 'Closed')
```

### 3.1 Validation Thresholds
Before committing transactions or compiling media files, the Archiver checks the accumulated frame count against the system configuration parameter `MIN_EVENT_FRAMES` (configured in `.env`, typically set to `5` frames).

* **Flicker Dismissal (Frames < Threshold):** If the session expires in Redis but has accumulated fewer than the required frames, it is flagged as a false positive. The local `/tmp/sessions/{session_id}/` folder is deleted, and the session is discarded. No database rows or object storage files are generated.
* **Incident Confirmation (Frames >= Threshold):** If the session crosses the threshold, it is validated as a true incident. The parent database record is written, and historical frame logging begins.

---

## 4. Multi-Stage Database Persistence

The Archiver uses Go-based repositories to manage transaction states across the session lifecycle:

### Phase 1: Parent Session Inception (Incident Validated)
When the active frame sequence count reaches the `MIN_EVENT_FRAMES` limit, the worker executes a single `INSERT` statement via `CreateSession` to register the session in PostgreSQL:

```sql
INSERT INTO event_sessions (session_id, camera_id, class_name, severity, status, started_at, peak_confidence, frame_count)
VALUES ($1, $2, $3, $4, 'active', $5, $6, $7)
```

---

### Phase 2: High-Frequency Time-Series Logging (Ingestion Run)
From the validation point onward, every subsequent frame payload (containing coordinates, captured timestamp, and sequence index) is written to the TimescaleDB hypertable `detection_frames` in real-time via `CreateFrame`:

```sql
INSERT INTO detection_frames (session_id, camera_id, captured_at, sequence_num, bbox_x, bbox_y, bbox_w, bbox_h, confidence, raw_detections)
VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10)
```

---

### Phase 3: Session Closure & S3 Alignment (Expiry State)
When the inactive session tracker expires in Redis, the archiver closes the session in PostgreSQL via `UpdateSession`, updating its status and linking the compiled S3 clip key:

```sql
UPDATE event_sessions 
SET status = 'closed', ended_at = $1, duration_seconds = $2, peak_confidence = $3, frame_count = $4, clip_key = $5
WHERE session_id = $6
```

---

## 5. FFmpeg Video Compilation Pipeline

For validated incident sessions, the Archiver uses an asynchronous command pipeline to compile the buffered JPEG files into a compressed MP4 video file.

```go
// Command: ffmpeg -y -framerate 5 -i /tmp/sessions/ID/%04d.jpg -c:v libx264 -pix_fmt yuv420p /tmp/sessions/ID/clip.mp4
cmd := exec.CommandContext(ctx, "ffmpeg", 
    "-y",                             // Overwrite existing files on collision
    "-framerate", "5",                // Set input framerate matching descaling output
    "-i", inputPattern,               // Input sequence (e.g. /tmp/sessions/ID/%04d.jpg)
    "-c:v", "libx264",                // Set video encoder codec to H.264
    "-pix_fmt", "yuv420p",            // Force standard YUV pixel color formatting (highly compatible)
    localClipPath,                    // Output file path destination
)
```

### Encoding Specifications
* **Framerate Offset:** Configured to compile at **5 FPS** to match the descaled inference framerate. This ensures the output video plays back in real-time rather than appearing sped up.
* **Color Compatibility:** Standardizes the pixel format using `-pix_fmt yuv420p`. This is required because many browsers (including Safari and older Chrome engines) cannot play back MP4 files with non-standard pixel configurations.

---

## 6. S3 Archive Filters & Severity Classification

To **prevent** non-critical events from saturating storage disk capacities, the system applies **Severity Classification Rules** (`internal/archiver/helpers.go`):

```go
func classifySeverity(situations []models.SituationLabel) models.Severity {
	for _, s := range situations {
		switch s {
		case "fire", "fight":
			return models.SeverityCritical
		case "smoke", "ppe-violation", "crowd":
			return models.SeverityWarning
		case "animal", "person", "vehicle":
			return models.SeverityLow
		}
	}
	return models.SeverityWarning
}
```

* **Urgency Resolution:** Situations are categorized into **three** severity tiers: `critical` (violence and fire), `warning` (crowd, ppe and smoke), and `low` (animal and vehicle).
* **Archive Thresholding:** On session closure, the system compares the calculated severity against the configuration parameter `MIN_ARCHIVE_SEVERITY` (configured in `.env`):
  * **Passes Threshold:** The compiled MP4 video is uploaded to the MinIO `sentinel-clips` bucket and linked in PostgreSQL.
  * **Below Threshold:** The video is discarded from the local `/tmp` folder, and the S3 pointer remains null. This optimizes storage by restricting video archives to genuine high-priority incidents.