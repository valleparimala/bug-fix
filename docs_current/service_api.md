# 2.5 Go API Service Architecture

This document provides a technical breakdown of the Go API Service (`cmd/api`), focusing on its routing engine, handler mechanics, WebSocket broadcast hub, real-time MJPEG stream generation, and PostgreSQL data repository implementations.

---

## 1. Service Overview

The Go API service serves as the central communication gateway for Sentinel-AI. Built on top of the high-performance **Chi router**, the service provides:
1. **REST Endpoints:** Allows CRUD management of system cameras, ONVIF discovery, historical event sessions and vehicle sessions.
2. **MJPEG live view:** `GET /api/cameras/{id}/stream` serves the edge live view (a bounded RabbitMQ queue per viewer).
3. **Dynamic MJPEG Streaming Engine:** Bridges RabbitMQ frame queues and standard HTTP multipart protocol writes, enabling browser-compatible, low-latency live camera views.

```
                  ┌────────────────────────────────────────┐
                  │            Client Browser              │
                  └─────────┬──────────────┬───────────────┘
                            │              │
         (HTTP GET Request) │              │ (WebSocket Connection)
                            ▼              ▼
                 ┌──────────────────┐   ┌──────────────────┐
                 │   Chi Router     │   │ WebSocket Hub    │
                 └──────────┬───────┘   └──────────▲───────┘
                            │                      │ (Internal Event
                            ▼ (REST Endpoints)     │  Broadcast)
                 ┌──────────────────┐              │
                 │ Handler Actions  │ ─────────────┘
                 └──────────┬───────┘
                            │
              ┌─────────────┴─────────────┐
              ▼                           ▼
    ┌──────────────────┐        ┌──────────────────┐
    │ SQL Repositories │        │  RabbitMQ Bus    │
    │   (pgxpool)      │        │  (mjpeg/events)  │
    └──────────────────┘        └──────────────────┘
```

---

## 2. Router & Middleware Architecture

The routing infrastructure is defined inside `internal/api/router.go`. It organizes APIs into public groups, dynamic stream paths, and protected routes.

### 2.1 Core Middlewares

* **CORS Middleware:** Injects standard security headers (`Access-Control-Allow-Origin: *`, allowed verbs, and custom authorization headers) to handle cross-origin browser requests. It intercepts `OPTIONS` preflight requests and resolves them with an immediate `HTTP 200 OK` status.
* **Metrics Middleware:** Integrates with the Prometheus client library to record latency metrics. It monitors request pathways and HTTP status outputs inside standard counter/histogram vectors (`sentinel_http_requests_total` and `sentinel_http_request_duration_seconds`).
* **RequestID & Recoverer:** Attaches tracing IDs to incoming HTTP context headers and catches runtime panics to prevent global server crashes.

### 2.2 Security
The API has no authentication (the JWT middleware was removed). Run it only on a trusted network or behind a reverse proxy until auth is added.

## 3. REST Endpoint Mappings

| Method | Endpoint | Handler Action | Access | Role / Notes |
| :--- | :--- | :--- | :--- | :--- |
| **GET** | `/health` | `Health` | Public | Standard service health status diagnostic checks |
| **GET** | `/metrics` | `promhttp.Handler` | Public | Exposes Prometheus internal system performance matrices |
| **GET** | `/ws/events` | `hub.ServeWS` | Public | Upgrades client HTTP connection to a persistent WebSocket |
| **GET** | `/api/cameras` | `cameraH.List` | Public | Lists all camera profiles saved in the database |
| **POST** | `/api/cameras` | `cameraH.Create` | Public | Saves a new manual RTSP stream configuration |
| **POST** | `/api/cameras/upload` | `cameraH.Upload` | Public | Uploads local video files and registers them as active inputs |
| **POST** | `/api/cameras/discover` | `cameraH.DiscoverNVR` | Public | Runs ONVIF discovery, retrieves device hardware specifications, validates credentials, filters existing database records, and prevents duplicate RTSP stream registration. |
| **GET** | `/api/cameras/{id}` | `cameraH.Get` | Public | Fetches detailed parameters for a designated camera |
| **DELETE**| `/api/cameras/{id}` | `cameraH.Delete` | Public | Deletes a camera and removes associated local video files |
| **GET** | `/api/cameras/{id}/stream` | `cameraH.Stream` | Public | Direct low-latency MJPEG video streaming |
| **GET** | `/api/events` | `eventH.List` | Bypassed | Lists and filters historical event sessions (supports limit/offset). `unread=true` returns the review queue: closed vehicle tracks with no plate, at least 3 frames, not dismissed, from cameras whose `gate_role` is `entry` or `exit` (a `general` camera writes no visit, so its tracks are not queued; switching it to a gate role lists its earlier unread tracks) |
| **GET** | `/api/events/stats/total_count` | `eventH.GetTotalCount`| Bypassed | Fetches aggregated counts for KPI widgets on the dashboard |
| **POST**| `/api/events/{id}/acknowledge`| `eventH.Acknowledge`| Bypassed | Optimistically acknowledges and closes an active event session |
| **POST**| `/api/events/{id}/resolve` | `eventH.Resolve` | Bypassed | Resolves an event session, updating database fields |
| **POST**| `/api/events/{id}/identify` | `eventH.Identify` | Bypassed | Body `{plate, operator}`. The plate an operator read off an unread track's snapshot: runs the gate ledger like an automatic read (visit opened/closed with the track's camera, time, snapshot and box), marks the track `read_by: operator` and the visit `entry_read_by`/`exit_read_by`. 400 if not an Indian plate or `operator` is empty (all three review actions require the name), 404 unknown track |
| **POST**| `/api/events/{id}/dismiss` | `eventH.Dismiss` | Bypassed | Body `{operator, reason}`. Takes a track out of the review queue without a plate; `reason` is `not_a_vehicle` (default) or `already_logged` (the same vehicle is in the log from another track of the same pass), stored on the track as `review_reason`. 400 on an unknown reason |
| **POST**| `/api/vehicle-sessions/{id}/acknowledge` | `eventH.AcknowledgeVehicleSession` | Bypassed | Body `{operator}`. Marks a prolonged or orphan visit as reviewed (`reviewed_by`, `reviewed_at`); the status is not changed, no exit is invented |
| **GET** | `/api/vehicle-sessions` | `eventH.ListVehicleSessions` | Bypassed | Gate visits (entry/exit pairs), newest first. Query: `since` (RFC3339, entry **or** exit at/after it), `status` (OPEN/CLOSED/PROLONGED/ORPHAN_EXIT), `plate` (contains; case and spaces ignored), `limit` (default 1000, max 5000), `offset`. Invalid values are ignored. Each side also carries `entry_dwell_seconds` / `exit_dwell_seconds` (how long the vehicle stood at that camera: its track's first to last sighting; a running count, a few seconds behind, while the track is open and the final value once it closed; absent when the track is unknown) and `entry_dwell_live` / `exit_dwell_live` (true while the track is open and the vehicle was seen in the last 10 s; a track stays open `SESSION_IDLE_SECONDS` (90 s as shipped) after the vehicle has gone, but the flag turns false after 10 s and the dwell stays where it stopped). |

---

## 4. Real-Time MJPEG Streaming Engine

The endpoint `/api/cameras/{id}/stream` provides a custom streaming mechanism that converts internal RabbitMQ binary frame queues into standard multipart browser-compatible HTTP streams.

```go
func (h *CameraHandler) Stream(w http.ResponseWriter, r *http.Request) {
    cameraIDStr := chi.URLParam(r, "id")
    ch, _ := h.conn.Channel()
    defer ch.Close()

    // 1. Declare a temporary, exclusive queue that auto-deletes when client disconnects
    queueName := fmt.Sprintf("stream-%s-%s", cameraIDStr, uuid.New().String()[:8])
    q, _ := ch.QueueDeclare(queueName, false, true, true, false, nil)

    // 2. Bind the temporary queue to the Topic Exchange under the routing key
    _ = ch.QueueBind(q.Name, "frames.full."+cameraIDStr, "sentinel", false, nil)

    // 3. Consume the stream
    deliveries, _ := ch.Consume(q.Name, "", true, true, false, false, nil)

    // 4. Configure standard multipart HTTP headers
    w.Header().Set("Content-Type", "multipart/x-mixed-replace; boundary=frame")
    w.Header().Set("Cache-Control", "no-cache, private")
    w.Header().Set("Connection", "close")

    // 5. Streaming Loop
    for {
        select {
        case <-r.Context().Done(): // Client closed the tab / browser
            return
        case d := <-deliveries:
            var msg models.FrameMessage
            _ = json.Unmarshal(d.Body, &msg)

            // Write JPEG boundary delimiters
            _, _ = fmt.Fprintf(w, "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n", len(msg.FrameData))
            _, _ = w.Write(msg.FrameData)
            _, _ = w.Write([]byte("\r\n"))

            // Flush the buffer down the TCP socket immediately
            if flusher, ok := w.(http.Flusher); ok {
                flusher.Flush()
            }
        }
    }
}
```

### Key Performance Patterns
* **Zero Persistence:** Uses a temporary, exclusive, auto-deleting RabbitMQ queue. When a user closes the browser stream tab, the connection context (`r.Context().Done()`) cancels, cleanly releasing all allocated resources.
* **Non-Blocking Write Pipeline:** Uses `http.Flusher` to push raw image bytes down the TCP stack immediately, maintaining sub-second live streaming latencies.

---

## 5. WebSocket Broadcast Hub

The WebSocket implementation (`internal/api/websocket/hub.go`) acts as a thread-safe broadcast router. It maps incoming detection payloads from RabbitMQ directly to connected web clients.

```go
type Hub struct {
	mu      sync.RWMutex
	clients map[*websocket.Conn]struct{}
}
```

### 5.1 Connection Lifecycle
1. **Upgrade:** When `/ws/events` is called, the gorilla WebSocket upgrader converts the standard HTTP call to a TCP socket connection.
2. **Draining:** A reader loop runs in a dedicated goroutine. It discards incoming client messages, waiting exclusively for connection failures or client-side socket terminations:
   ```go
   go func() {
       defer func() {
           h.mu.Lock()
           delete(h.clients, conn)
           h.mu.Unlock()
           conn.Close()
       }()
       for {
           if _, _, err := conn.ReadMessage(); err != nil { return }
       }
   }()
   ```
3. **Broadcasting:** When a detection event occurs, the `Broadcast` method iterates across all active client mappings, writing JSON payloads concurrently using write locks to prevent collision.

### 5.2 Server Integration Loop
Upon server startup, the execution engine (`internal/api/server.go`) binds an asynchronous thread to consume incoming alerts from RabbitMQ on the queue `api.events` (under the routing key `events.detection`). 

```go
err := s.consumer.Consume(ctx, s.queue, s.routingKey, "api-ws", 64, func(ctx context.Context, body []byte) error {
    var event models.DetectionEvent
    _ = json.Unmarshal(body, &event)
    s.hub.Broadcast(event) // Broadcasts the payload over WebSockets
    return nil
})
```

---

## 6. SQL Repository Data Persistence Layer

SQL Repositories use `pgxpool` to execute queries directly. This avoids the overhead of complex ORM engines and ensures fast data retrieval.

### - Camera Repository (`internal/db/repository/cameras.go`)
Manages the camera configurations database.
* **`List(ctx)`**: Queries camera configurations ordered alphabetically by name.
* **`Create(ctx, camera)`**: Inserts a new record, returning the system-allocated UUID.
* **`Delete(ctx, id)`**: Deletes the database record, cascading deletions to `event_sessions`.


### - Event Repository (`internal/db/repository/events.go`)
A robust persistence client that coordinates analytical sessions and frame database logs.
* **`List(ctx, filter)`**: Builds conditional SQL queries dynamically based on incoming parameters (camera, class, status, timeframe). Each event carries `snapshot_url` (the local snapshot path, served by nginx under `/media/`).
* **`GetStats(ctx)`**: Executes database aggregations to fetch overall system event metrics and category counts:
  ```sql
  SELECT COUNT(*), COALESCE(COUNT(*) FILTER (WHERE severity = 'critical'), 0) 
  FROM event_sessions;
  ```
* **`ListVehicleSessions(ctx, filter)`**: Gate visits for the Vehicles tab and the Gate Monitor wallboard. `VehicleSessionFilter` carries `Since`, `Status`, `Plate`, `Limit`, `Offset`; the list is always bounded (1000 rows by default, 5000 at most) because the dashboards poll it every few seconds. `DUPLICATE` rows are never returned.
* **`IdentifyEvent` / `DismissEvent` / `AcknowledgeVehicleSession`**: the review-queue actions behind the endpoints above. `EnsureGateColumns` (called by the archiver at start-up) adds the columns of migrations 003/004 to databases that predate them.
* **`CreateSession(ctx, session)`**: Creates a new session record when an event crosses the validation frame threshold (`MIN_EVENT_FRAMES`).
* **`UpdateSession(ctx, sessionID, endedAt, duration, peakConf, frames)`**: Atomically closes an active session, calculates its final duration.

---

## 6.1 NVR Discovery & Duplicate-Prevention Mechanics

The NVR Discovery endpoint (`POST /api/cameras/discover`) handles stream discovery from physical Network Video Recorders, applying proactive credential validation and database deduplication:

### 0. Request
```json
{"ip_address": "192.168.5.220:8899", "username": "admin", "password": "..."}
```
* `ip_address`: IPv4 or hostname, optionally with `:port`. ONVIF names no port; the device service is wherever the device's web server is (80 on Hikvision/Dahua/Uniview NVRs, 8899 on XM/ESEE OEM cameras, 8000 on Reolink, 2020 on Tapo). An optional integer `port` field is accepted instead of the suffix; the two must agree. With neither, **80** is used.
* `username` / `password`: the device's ONVIF account, both required. There are no default credentials: a blank field is a **400**, never a guessed login.
* **400** `{"error": "..."}` when the address cannot be dialled: empty, a URL or path (`http://…`), a port outside 1–65535, or the suffix and the `port` field disagree.
* All three ONVIF calls (`GetDeviceInformation`, `GetProfiles`, `GetStreamUri`) go to that `host:port`; the camera rows keep the bare host as `location`.

### 1. Dual-Phase Credential Validation
Before querying individual camera channels, the handler validates NVR authentication parameters:
* It calls `onvifGetDeviceInfo` to request NVR system properties (Manufacturer, Model, Firmware, and Serial Number).
* It then asks `GetCapabilities` (category Media) where the media service is: `/onvif/media` on Dahua, `/onvif/Media` on Hikvision, `/onvif/media_service` on XM/ESEE OEM cameras. Only the path of the advertised XAddr is used, on the `host:port` the operator typed (devices behind NAT advertise addresses nobody can reach). Without a usable answer the path is `/onvif/media`. `GetProfiles` and `GetStreamUri` go to that URL.
* Every request carries a WS-Security UsernameToken digest with a `crypto/rand` nonce.
* A failure of that call, or of `GetProfiles`, is classified (`discoverFailure`) so the operator fixes the right thing. The response is `{"error": "<message>"}` with:
  * **401** only when the device itself refused the credentials (HTTP 401, or the `NotAuthorized` SOAP fault that Dahua/Hikvision send with HTTP 400).
  * **502** `Nothing answered at <host:port> …` when no connection could be made (wrong IP, or ONVIF on another port than the one tried: many cameras use 8899 or 8080).
  * **502** `<host:port> answered, but not as an ONVIF device: …` when a web page or an unparsable reply came back (first line, cut at 160 characters).
* Each failure is logged at warn level with the host, the step (`device_info`, `profiles`) and the raw error, so a site visit can be diagnosed from `docker compose logs api`.

### 2. Stream Deduplication and Credential Refresh
Discovery is additive and repeatable; it never removes or re-creates a camera:
* The registered cameras are read first (`h.repo.List`); if that fails the request is a **500** rather than a second copy of every channel.
* A stream is identified by its RTSP URL **without the credentials** (`streamKey`). The same channel discovered with another account is the same camera.
* For each channel's main stream (`planStream`): unknown → registered switched off; registered with the same URL → `duplicates`; registered with other credentials (the device's password was changed) → the existing row's `rtsp_url` is updated in place, its Monitor state, name and gate role untouched → `updated`.
* A profile whose `GetStreamUri` fails, or a row that could not be updated, is listed in `skipped` and logged at warn level, so the operator knows why a channel is missing.
* Response: `{"success": true, "cameras_found": N, "items": [...], "duplicates": [...], "updated": [...], "skipped": [...], "hardware": {...}, "max_active": N}`.
* Not yet enforced by the database: there is no unique index on `cameras.rtsp_url`, so two discoveries running at the same moment from two browsers can still register a channel twice (planned as a partial unique index, migration 006).

### 3. Hardware Metadata Extraction
Upon successful discovery, the NVR's hardware signature (retrieved during validation) is returned alongside the camera lists:
* **Manufacturer:** Identifies hardware vendor (e.g., Dahua, Hikvision).
* **Model & Firmware:** Captures device specification profiles and operating firmware versions.
* **Serial Number:** Captures physical device identifiers for hardware-audit logging.

## Notes (current behaviour)
* `POST /api/cameras/discover` (ONVIF) pairs each channel's streams and keeps only the highest-resolution one as `rtsp_url` (the AI and the live view read it); the sub-stream is dropped. Hikvision (`/Streaming/Channels/<N><SS>`) and Dahua (`channel=N&subtype=S`) are supported.
* `DELETE /api/cameras/{id}` soft-deletes the row only. Source files under `/videos` are never removed.
* Routes: `/health`, `/metrics`, `/api/cameras*`, `/api/cameras/{id}/stream`, `/api/events*`, `/api/vehicle-sessions`. There are no `/api/settings`, `/api/alerts`, `/api/events/{id}/clip` or WebSocket routes.
