# 2.5 Go API Service Architecture

This document provides a technical breakdown of the Go API Service (`cmd/api`), focusing on its routing engine, handler mechanics, WebSocket broadcast hub, real-time MJPEG stream generation, and PostgreSQL data repository implementations.

---

## 1. Service Overview

The Go API service serves as the central communication gateway for Sentinel-AI. Built on top of the high-performance **Chi router**, the service provides:
1. **REST Endpoints:** Allows CRUD management of system cameras, system-wide configurations, and historical event sessions.
2. **WebSocket Broadcast Tunnel:** Establishes persistent WebSocket links to stream incoming AI alerts straight to the frontend dashboard.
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

### 2.2 Security Configuration (JWT Bypass)
For ease of setup during testing, the token validation middleware (`apimw.JWTAuth`) inside the `/api/events` and `/api/alerts` routing groups is **temporarily commented out**:

```go
// Protected API routes (JWT Auth bypassed during testing)
api.Group(func(protected chi.Router) {
    // protected.Use(apimw.JWTAuth(jwtSecret)) -- Bypassed
    protected.Route("/api/events", func(er chi.Router) { ... })
})
```

---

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
| **GET** | `/api/settings` | `settingsH.Get` | Public | Retrieves active system configurations as a JSON payload |
| **PUT** | `/api/settings` | `settingsH.Update` | Public | Overwrites configuration settings and broadcasts updates over RabbitMQ |
| **GET** | `/api/events` | `eventH.List` | Bypassed | Lists and filters historical event sessions (supports limit/offset) |
| **GET** | `/api/events/stats/total_count` | `eventH.GetTotalCount`| Bypassed | Fetches aggregated counts for KPI widgets on the dashboard |
| **GET** | `/api/events/{id}/clip` | `eventH.GetClipURL` | Bypassed | Retrieves secure pre-signed download URLs for event MP4s |
| **POST**| `/api/events/{id}/acknowledge`| `eventH.Acknowledge`| Bypassed | Optimistically acknowledges and closes an active event session |
| **POST**| `/api/events/{id}/resolve` | `eventH.Resolve` | Bypassed | Resolves an event session, updating database fields |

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
* **`Delete(ctx, id)`**: Deletes the database record, cascading deletions to downstream child tables (`event_sessions`, `detection_frames`).

### - Settings Repository (`internal/db/repository/settings.go`)
Accesses and updates system parameters.
* **`Get(ctx)`**: Selects the configuration JSON payload from the database (`system_settings WHERE id = 1`).
* **`Update(ctx, json)`**: Overwrites the dynamic parameters JSON payload, tracking the modification timestamp.

### - Event Repository (`internal/db/repository/events.go`)
A robust persistence client that coordinates analytical sessions and frame database logs.
* **`List(ctx, filter)`**: Builds conditional SQL queries dynamically based on incoming parameters (camera, class, status, timeframe). It translates S3 paths (`s3://sentinel-clips/...`) into direct browser-accessible URLs before returning payload arrays.
* **`GetStats(ctx)`**: Executes database aggregations to fetch overall system event metrics and category counts:
  ```sql
  SELECT COUNT(*), COALESCE(COUNT(*) FILTER (WHERE severity = 'critical'), 0) 
  FROM event_sessions;
  ```
* **`CreateSession(ctx, session)`**: Creates a new session record when an event crosses the validation frame threshold (`MIN_EVENT_FRAMES`).
* **`UpdateSession(ctx, sessionID, endedAt, duration, CONF, frames, clipKey)`**: Atomically closes an active session, calculates its final duration, and links the compiled S3 clip key.
* **`CreateFrame(ctx, frame)`**: Writes frame-by-frame metadata directly to the partitioned TimescaleDB hypertable (`detection_frames`).

---

## 6.1 NVR Discovery & Duplicate-Prevention Mechanics

The NVR Discovery endpoint (`POST /api/cameras/discover`) handles stream discovery from physical Network Video Recorders, applying proactive credential validation and database deduplication:

### 1. Dual-Phase Credential Validation
Before querying individual camera channels, the handler validates NVR authentication parameters:
* It calls `onvifGetDeviceInfo` to request NVR system properties (Manufacturer, Model, Firmware, and Serial Number).
* If the NVR rejects the credentials, the SOAP exchange returns a standard HTTP 401 response, and the handler exits immediately with an authorization error payload, preventing subsequent connection timeout attempts.

### 2. Stream Deduplication
To prevent database corruption and concurrent stream conflicts:
* The handler retrieves all currently registered RTSP URLs from the PostgreSQL database (`h.repo.List`).
* During profile iteration, each resolved media URI is compared against existing streams.
* If a matching URI is detected, the handler skips the PostgreSQL write step, registers the skipped camera's name in a `duplicates` array, and continues processing the remaining channels.

### 3. Hardware Metadata Extraction
Upon successful discovery, the NVR's hardware signature (retrieved during validation) is returned alongside the camera lists:
* **Manufacturer:** Identifies hardware vendor (e.g., Dahua, Hikvision).
* **Model & Firmware:** Captures device specification profiles and operating firmware versions.
* **Serial Number:** Captures physical device identifiers for hardware-audit logging.