# Sentinel AI — CCTV Intelligence

Real-time threat detection for large camera estates.  
**Go 1.24 monorepo · RabbitMQ · TimescaleDB · Standalone React UI**

---

## What it does

Sentinel AI ingests camera streams, runs AI-based object and tracking detection, and surfaces alerts through a live operator dashboard with WebSocket push. The system is entirely database-driven and dynamically adapts to camera uploads, stream starts, and deletions in real-time.

### Detection types

| Category | Target Classes | UI Master Label |
|---|---|---|
| Person | `person` | Person Present |
| Vehicle | `car`, `truck`, `bus`, `motorcycle`, `bicycle` | Vehicle Detected |
| Animal | `bird`, `cat`, `dog`, `horse`, `sheep`, `cow`, ... | Animal Detected |
| Crowd | Evaluated dynamically (3+ persons in a single frame) | Crowd Detected |
|PPE Violation|||

---

## Quick Start (Hybrid Development Mode)

Run the infrastructure and web layers in Docker, and run the Python YOLOv11x AI worker locally.

```bash
# 1. Copy env parameters
cp .env.example .env

# 2. Build and start the infrastructure
cd infra/docker
docker compose up --build

# 3. Start your local Python AI Worker (In a separate terminal)
#    (Requires: pip install ultralytics pika opencv-python torch)
cd internal/inference
python main.py
```

## Architecture

```
[ Ingestion Service ]
                        │
                        ├──► publishes "frames.full.<camera_id>" ─────► [ stream-cameraID-xxxx ] ──► Live Tab Stream (25 FPS)
                        │
                        └──► publishes "frames.sampled.<camera_id>" ──► [ inference.frames ] ─────► [ Python YOLO ] (5 FPS)
                                                                                                           │
                                                                                                   publishes "events.detection"
                                                                                                           │
                                                         ┌─────────────────────────────────────────┴────────────────┐
                                                         ▼                                         ▼                ▼
                                              [ api.events ] (Queue)                      [ alerting.events ]    [ archiver.events ]
                                                         │                                         │                │
                                                   Go API WS Hub                              Go Alerting       Go Session Manager (Redis)
                                                         │                                         │                │
                                                React Bounding Boxes                        Emails/Webhooks     Postgres Sessions Table
```

### Services

| Service | Path | Port | Role |
|---|---|---|---|
| API | `cmd/api/` | 8000 | REST endpoints + WebSocket `/ws/events` |
| Ingestion | `cmd/ingestion/` | — | Dynamic DB-polling worker. Spawns ffmpeg loops on the fly |
| Inference | `internal/inference/main.py` | — | Python YOLO → publishes detections |
~~| Alerting | `cmd/alerting/` | — | Situations → SMTP / webhook |~~
| Archiver | `cmd/archiver/` | — | Stateful Event Session Manager (Redis Shadow Keys + TimescaleDB) |
| Dashboard | `frontend/dashboard/` | 5173 | Standalone CDN React, served by nginx |

### RabbitMQ topology

Exchange: sentinel (topic type, durable)

| Routing key | Producer | Consumers |
|---|---|---|
| frames.full.<camera_id> |	Ingestion |	Go API Stream handler |
| frames.sampled.<camera_id> 	Ingestion |	Python Inference service |
| events.detection | Inference | API, Alerting, Archiver |

---

## Environment Variables

See [.env.example](.env.example) for the full list. Key variables:

| Variable | Default | Description |
|---|---|---|
| `SIMULATION_MODE` | `true` | No cameras or GPU needed |
| `SIM_CAMERA_COUNT` | `16` | Number of virtual cameras |
| `SIM_EVENT_RATE` | `0.15` | Fraction of frames that produce detections |
| `SIM_FPS` | `1` | Simulated frame rate per camera |
| `CAMERA_RTSP_URLS` | — | Real cameras: `id=rtsp://host/path,...` |
| `MODEL_PATH` | `/models/yolo11.engine` | TensorRT engine path (production) |
| `JWT_SECRET` | `change-me` | **Must change in production** |

---

## API Reference

Base URL: `http://localhost:8000`

| Method | Path | Description |
|---|---|---|
| `GET` | `/health` | Health check |
| `POST` | `/api/cameras/upload` | Upload video files (Multipart Form) and register as cameras |
| `GET` | `/api/cameras` | List cameras |
| `GET` | `/api/cameras/{id}/stream` | Live MJPEG stream |
| `DELETE` | `/api/cameras/{id}` | Cascade deletes camera, database records, and video file |
| `GET` | `/api/v1/events` | List detection events (paginated) |
| `WS` | `/ws/events` | Live event stream (JSON `DetectionEvent`) |

---

## Development

### Add a new detection type

<!-- 1. Add constant in `internal/models/models.go`
2. Add rule in `internal/inference/classifier.go` → `Classify()`
3. Add synthetic detections in `internal/inference/sim_detector.go` -->
- New model and proper category in `demo_yolo.py`
- Include in `internal/archiver/worker.go` file
- Update `frontend/dashboard/data.jsx` (INCIDENT_TYPES, CLASS_NAMES)
<!-- 5. Update `frontend/dashboard/ui.jsx` (TypeBadge color map) -->

See [CLAUDE.md](CLAUDE.md) for detailed instructions and all other extension points.

---

## Observability

| URL | Tool |
|---|---|
| http://localhost:15672 | RabbitMQ management UI |
| http://localhost:9001 | MinIO console |
| http://localhost:9090 | Prometheus |
| http://localhost:3000 | Grafana |

---

## Advanced Ingestion & Inference Pipelines

### Dynamic Ingestion Scheduling
The Ingestion service polls the PostgreSQL `cameras` table every 5 seconds. If a camera is dynamically uploaded, it instantly spawns a background `ingestion.Worker` goroutine. If a camera is deleted, it cancels that worker's Go context, terminating the underlying `ffmpeg` process. Local video files use `ffmpeg`'s `-re` flag to force streaming at real-time, native playback speeds.

### Dual-FPS Stream Split (Topic Routing)
To optimize RabbitMQ throughput and CPU utilization:
*   **Live Stream (`frames.full.<camera_id>`)**: Ingestion publishes every frame (25/30 FPS) for smooth operator viewing.
*   **AI Inference (`frames.sampled.<camera_id>`)**: Ingestion publishes only every 5th frame (using `Sampler`) to throttle AI background workloads to a clean 5 FPS, cutting GPU processing and queue bandwidth by 80%.

### Stateful Event Session Manager
To prevent database bloat (e.g., writing 50 separate rows for a single 10-second crowd incident), the Archiver service uses a Redis-backed **Shadow Key Pattern**:
1. When an alert (`crowd` or `animal`) starts, a parent `event_sessions` record is written to Postgres, and two keys are written to Redis: `session:cam:class` (5-second active TTL) and `session_meta:cam:class` (1-hour metadata TTL).
2. As long as frames continue to detect the event, the active TTL is refreshed, and individual bounding box coordinates are written to the `detection_frames` child hypertable in TimescaleDB.
3. When the event ends, the active TTL expires. The Go background listener catches the expiry, reads the shadow metadata from the alive key, calculates the final duration, and marks the Postgres session as `closed`.

---

## Connecting Physical Cameras (Dahua NVRs)

Enterprise NVRs ship with strict security defaults that will block automated FFmpeg/OpenCV pipelines (resulting in 401 Unauthorized errors). If you are connecting a physical Dahua NVR to Sentinel AI, you must configure the following:

### 1. NVR Security Settings
Log into the Dahua NVR Web UI and make these changes:
- **Disable TLS**: Go to Security -> A/V Encryption and turn **OFF** RTSP over TLS. FFmpeg cannot natively handle TLS handshakes for RTSP without custom compilation.
- **Create a Dedicated AI User**: Do not use the main admin account. Modern Dahua firmware forces "Digest" authentication (MD5/SHA256) which breaks if your password contains special characters (like @) due to URL-encoding mismatches.
Go to Account -> User -> Add User.
Create a user (e.g., yolo) with a strictly alphanumeric password (e.g., Vision2024).
Grant this user **only** Live View permissions.
### 2. The Dahua RTSP URL Format
Use the following format when registering cameras in the Sentinel DB. Note that rtsp_transport tcp is already handled natively by the Go Ingestion worker.
```
rtsp://[username]:[password]@[nvr_ip]:554/cam/realmonitor?channel=[channel_number]&subtype=[stream_type]
```
- channel=1: The camera channel on the NVR (1, 2, 3, etc.)
- subtype=0: Main Stream
- subtype=1: Sub Stream

**Example**: rtsp://yolo:Vision2024@192.168.0.146:554/cam/realmonitor?channel=1&subtype=0

*(Note: If you MUST use a password with an @ symbol, you must URL-encode it as %40 in the connection string, otherwise the FFmpeg parser will fail to resolve the NVR IP address).*

## Production Deployment

1. Set `SIMULATION_MODE=false`
2. Set `CAMERA_RTSP_URLS` (or migrate to DB-driven camera registry)
3. Set a strong `JWT_SECRET`
4. Replace `StubDetector` with a YOLO/TensorRT binding — see [CLAUDE.md](CLAUDE.md)
5. Enable GPU in `infra/docker/docker-compose.yml` (uncomment `deploy.resources`)
6. Scale ingestion: `docker compose up ingestion --scale ingestion=20`
7. Scale inference with one GPU worker per device

---

## Governance Note

Face recognition (`SituationEmployeeRecognized`, `SituationRestrictedPerson`) must only be implemented with documented employee consent, role-based access controls, audit logs, data retention limits, and mandatory human review before any enforcement action.
