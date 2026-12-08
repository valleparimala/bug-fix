# 2.4 Redis Session State & Coordination

This document details the configuration, state machine transition models, and dual-key state expiration policies implemented within the Redis caching layer of Sentinel-AI.

---

## 1. Architectural Role of Redis

The platform processes high-velocity, stateless object detection metadata generated frame-by-frame by the Python YOLO worker. To avoid writing a new event log for every individual video frame (which would rapidly bloat the database), these detections must be grouped into cohesive, temporal occurrences called **Event Sessions**.

**Redis** serves as the transactional state broker. It handles:
* **Frame Deduplication:** Merges individual frame parameters belonging to a single continuous occurrence.
* **Debounce & De-flicker Tracking:** Introduces sliding temporal doors (grace windows) to survive brief tracking dropouts.
* **State Transition Control:** Acts as a temporal coordinator, publishing notifications when an inactive session should be closed and compiled.

---

## 2. The Dual-Key Pattern

Standard Redis keyspace expiration notifications (`__keyevent@*__:expired`) carry only the **name of the expired key**; the underlying value is deleted before the event is broadcast.

Because the system needs to read the session metadata (e.g., started time, frame count, peak confidence) **after** the sliding inactivity door closes to update the relational database and trigger video compilation, the `archiver` service implements a **Dual-Key Pattern**.

```
                        (Incoming Frame)
                               │
                               ▼
               ┌──────────────────────────────┐
               │    Write / Extend State      │
               └──────────────┬───────────────┘
                              │
               ┌──────────────┴───────────────┐
               ▼                              ▼
      [ Active Expiry Tracker ]      [ Metadata Key ]
      "session:cam01:crowd"          "session_meta:cam01:crowd"
      TTL: 5 Seconds                 TTL: 1 Hour
               │                              │
               ▼ (Inactivity > 5s)            │
       (Redis Key Expires)                    │
               │                              │
               ▼ (Keyspace Event)             │
       [ Expiry Listener ] ──────────────► [ Read Full State ]
               │                              │
               ├──────────────────────────────┘
               ▼
   [ Compile & Close Session ]
```

### 2.1 Key 1: Active Expiry Tracker
* **Schema:** `session:{camera_uuid}:{class_name}`
* **Example:** `session:00-00-00-01:crowd`
* **Value:** Empty String `""` (Used strictly as an active checkpoint)
* **TTL:** **5 Seconds** (Sliding Grace Window)
* **Role:** Acts as the session heartbeat. Every incoming frame matching this camera and category rewrites this key, resetting the TTL to 5 seconds. If no matching frames are received for 5 seconds, the key expires, triggering the database compilation routine.

### 2.2 Key 2: Shadow Metadata State
* **Schema:** `session_meta:{camera_uuid}:{class_name}`
* **Example:** `session_meta:00-00-00-01:crowd`
* **Value:** JSON payload of `SessionState`
* **TTL:** **1 Hour** (Extends beyond the sliding tracker key)
* **Role:** Holds the metrics accumulated over the session lifecycle. Because this key's TTL is set to 1 hour, its contents remain accessible for read operations when the Expiry Listener catches the deletion of the associated Active Expiry Tracker key.

---

## 3. Keyspace Notification Configuration

The `archiver` worker automatically configures the Redis server on startup to enable keyspace events. It then binds a persistent subscriber thread to monitor expiration channels across all database index spaces.

```go
// 1. Enable key expiration notifications ("Ex")
err := w.rdb.ConfigSet(ctx, "notify-keyspace-events", "Ex").Err()

// 2. Subscribe to expired events channel pattern across all database namespaces
pubsub := w.rdb.PSubscribe(ctx, "__keyevent@*__:expired")
```

---

## 4. Key Schemas & Payload Models

The value of the shadow metadata key (`session_meta:*`) is stored as a serialized JSON object mapping to the following Go structure:

```go
type SessionState struct {
	SessionID      uuid.UUID `json:"session_id"`      // Unique ID assigned on start
	CameraID       string    `json:"camera_id"`       // Source camera physical UUID
	ClassName      string    `json:"class_name"`      // Normalised category (e.g. fight, smoke)
	StartedAt      float64   `json:"started_at"`      // Epoch timestamp of first frame
	LastSeenAt     float64   `json:"last_seen_at"`     // Epoch timestamp of most recent frame
	FrameCount     int       `json:"frame_count"`     // Total raw JPEGs stored
	PeakConfidence float64   `json:"peak_confidence"` // Peak probability value recorded
}
```

---

## 5. State Machine Transition Flow

The lifecycle of an AI event session transitions through three states: **START**, **UPDATE**, and **EXPIRY (CLOSE)**.

### State 1: Inception (START)
Triggers when a frame with an alert situation is received, but no active session key exists in Redis.

1. The `archiver` checks for the existence of `session:{camera_uuid}:{class_name}`.
2. If `exists == 0`, a new `SessionID` (UUID) is generated.
3. The temporary folder directory `/tmp/sessions/{session_uuid}/` is constructed on local disk.
4. The initial `SessionState` structure is compiled (setting `FrameCount` to `1` and `StartedAt`/`LastSeenAt` to the current frame timestamp).
5. Both keys are saved concurrently:
   * `session:*` is written with a **5-second TTL**.
   * `session_meta:*` is written with a **1-hour TTL**.

---

### State 2: Accumulation (UPDATE)
Triggers when subsequent frame metadata matches an ongoing session.

1. The `archiver` detects that `session:{camera_uuid}:{class_name}` already exists.
2. The Go background worker reads the serialized metadata from `session_meta:{camera_uuid}:{class_name}`.
3. Values are updated:
   * `FrameCount` is incremented.
   * `LastSeenAt` is set to the current frame timestamp.
   * `PeakConfidence` is adjusted if the current frame's confidence value exceeds the existing record.
4. The decoded raw frame image bytes are saved sequentially to `/tmp/sessions/{session_uuid}/{sequence_num}.jpg`.
5. Both Redis keys are rewritten, resetting the Active Expiry Tracker's TTL back to **5 seconds**.

---

### State 3: Expiry (CLOSE & ARCHIVE)
Triggers automatically when no matching frames are received for 5 seconds.

1. The Redis server deletes the expired key `session:{camera_uuid}:{class_name}` and broadcasts an expiration event.
2. The `archiver`'s keyspace listener intercepts the event, parsing the camera ID and class name from the key.
3. It retrieves the metadata payload from the shadow key `session_meta:{camera_uuid}:{class_name}`.
4. **Validation Check:** If the session's **total frame count** is less than `MIN_EVENT_FRAMES` (configured in `.env`), the session is categorized as a **false positive** ("flicker"). The local `/tmp` directory is deleted, and no database or video compilation tasks are executed.
5. **Video Compilation:** If valid, the worker executes FFmpeg to compile the buffered JPEGs under `/tmp/sessions/{session_uuid}/*.jpg` into a single compressed `{session_uuid}.mp4` file.
6. **Snapshot only:** no clip is compiled or uploaded; the cover JPEG was already written to `/media/snapshots`.
7. **Relational Sync:** The parent database row in `event_sessions` (inserted when the session reached the validation threshold) is updated to `status = 'closed'`, its final duration is set, and the S3 location is linked.
8. **Cleanup:** The shadow metadata key (`session_meta:*`) is deleted from Redis, and the local `/tmp/sessions/{session_uuid}/` folder is cleared.

---

## 6. Next Idea: Spatial Session Association via IoU

The current session tracking implementation relies on a temporal debounce mechanism: any detection of the same category (e.g., `fight`) on the same camera within a sliding 5-second window is consolidated into a single session. 

While this is highly effective for **reducing database write volume**, it lacks spatial awareness. If two separate occurrences of the same event type happen simultaneously or sequentially in different areas of a camera’s view, they are merged into a single session.

### Proposed Upgrade: Bounding Box Intersection over Union (IoU)

To resolve this limitation, future iterations will implement **Spatial Session Association** using an IoU calculation layer to coordinate frame-to-frame session integrity:

```
                  [ Incoming Frame with Detection BBox ]
                                     │
                                     ▼
                [ Query Active Sessions Centroids from Redis ]
                                     │
                                     ▼
                     [ Calculate IoU Overlap Matrix ]
                                     │
                  ┌──────────────────┴──────────────────┐
                  ▼ (IoU > Threshold, e.g. 0.3)          ▼ (IoU < Threshold)
       [ Append to Existing Session ]             [ Initialize New Session ]
       (Reset 5s Sliding Redis TTL)               (Generate New Session UUID)
```

### Technical Integration Details

1. **Redis Coordinate Cache:**
   * Instead of storing an empty string in the active tracker key (`session:{camera_uuid}:{class_name}`), the system will store the last-known bounding box coordinates: `{x, y, w, h}`.
   * If a camera supports multiple concurrent detections of the same class (e.g., tracking three distinct vehicles), Redis will store a map of active session IDs alongside their corresponding spatial bounding boxes.

2. **Association Logic:**
   * Upon receiving a frame detection, the system retrieves all active bounding boxes for that class from Redis.
   * It calculates the intersection area divided by the union area (IoU) between the incoming box and the active cached boxes:
     $$\text{IoU} = \frac{\text{Area of Overlap}}{\text{Area of Union}}$$
   * If the maximum calculated **IoU is greater than a designated threshold** (e.g., `0.3` or `30%` overlap), the frame is associated with that specific session, updating its coordinate state in Redis and resetting its 5-second TTL.
   * If the **IoU is below the threshold**, it indicates a spatially distinct event. The system initializes a new, independent session with a unique UUID, preventing unrelated incidents from merging.