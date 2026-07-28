# Sentinel AI — Architecture

> Last updated June 2026 — Go 1.24 / RabbitMQ / Redis rewrite  
> See [../architecture.svg](../architecture.svg) for the full visual diagram.

---

## Overview

Sentinel AI is a real-time CCTV threat detection platform built as a Go monorepo with RabbitMQ as the event bus, Redis as the hot state-machine cache, and PostgreSQL/TimescaleDB for storage. 

```
Cameras / Videos
      │
      ├──► frames.full.<id> (25 FPS) ──────► [ stream-cameraID-xxxx ] ──► Live Tab Stream
      │
      └──► frames.sampled.<id> (5 FPS) ────► [ inference.frames ] ──────► [ Python YOLOv11x ]
                                                                                   │
                                                                             events.detection (publish)
                                                                                   ├─────► [API WebSocket]
                                                                                   ├─────► [Alerting]
                                                                                   └─────► [Archiver (Redis Sessions)]
```

---

## Services

### Ingestion (`cmd/ingestion/`)

**Role:** Dynamically poll PostgreSQL, parse camera sources, and split streams into dual-FPS topics on RabbitMQ.

*   **Dynamic Scheduler**: Polls the `cameras` table every 5 seconds. Spawns an isolated `Worker` goroutine for newly found active cameras, and cancels the Go context (terminating `ffmpeg` subprocesses) when cameras are deactivated or deleted.
*   **Real Mode**: Runs `ffmpeg` as a subprocess piping MJPEG stdout. Incorporates the `-re` flag for local files to read input at its native frame rate.
*   **Topic Split**:
    *   **Full Stream**: Publishes every frame (25/30 FPS) to `frames.full.<camera_id>`.
    *   **Sampled Stream**: Uses Go `Sampler` to publish only 1 out of 5 frames (5:1 descale) to `frames.sampled.<camera_id>` for AI workloads.

---

### Inference (`internal/inference/`)

**Role:** Consume sampled frames, run GPU-accelerated YOLOv11x, map detections to whitelist categories, and evaluate high-level situations.

*   **Technology**: Python 3.10+, PyTorch, Ultralytics YOLOv11x, ByteTrack tracking, and `pika`.
*   **GPU Warm-up**: Executes a dummy inference on a blank canvas at startup. This initializes PyTorch's CUDA context early *before* connecting to RabbitMQ, resolving `pika` blocking heartbeat timeouts.
*   **Classification**:
    *   Applies PyTorch-level class whitelisting (`classes=[0, 1, 2, ...]`) to filter out background objects.
    *   Groups classifications into four master categories: `person`, `vehicle_intrusion`, `animal`, and `crowd`.
    *   **Dynamic Crowd Box**: If 3 or more people are present in a frame, it computes the minimum and maximum spatial envelope coordinates, appending a master `"crowd"` bounding box to the payload.
*   **Output**: Publishes a unified flat JSON `DetectionEvent` to `events.detection`.

---

### API (`cmd/api/`)

**Role:** Public HTTP gateway, REST API, WebSocket event hub, and MJPEG streaming proxy.

*   **WebSocket Hub (`/ws/events`)**: Upgraded to bypass Chi logging and metrics middleware (avoiding the `http.Hijacker` response wrapping error). Broadcasts live `DetectionEvent` payloads.
*   **Live Stream (`/api/cameras/{id}/stream`)**: Publicly accessible MJPEG stream. It dynamically binds a temporary, exclusive, auto-deleted queue to RabbitMQ's `frames.full.<camera_id>` and flushes JPEG bytes down the TCP pipe.
*   **Config Endpoint (`/api/config`)**: Exposes runtime frame dimensions (`FRAME_WIDTH`, `FRAME_HEIGHT`) dynamically so the frontend is entirely resolution-agnostic (0-100% percentage scaling).
*   **Cascade Delete**: Executes a Go database transaction to wipe deleted cameras, along with all associated `alert_logs`, `clips`, `stream_health`, and `events`, while deleting the physical `.mp4` file from the `/videos` shared volume.

---

### Alerting (`cmd/alerting/`)

**Role:** Evaluate detection events against operator-configured rules and dispatch notifications.

- Consumes `alerting.events` queue
- Matches each event against `alert_rules` table (event type, camera scope, min confidence, cooldown period)
- Dispatches via SMTP email or HTTP webhook
- Records each dispatch to `alert_logs` (audit trail)

---

### Archiver (`cmd/archiver/`)

**Role:** Drive the Stateful Event Session state-machine and persist telemetry.

*   **Stateful Session Manager (Redis Shadow Keys)**:
    *   **START**: If no active `session:cam:class` key exists in Redis, generates a UUID, inserts an `"active"` parent record to PostgreSQL `event_sessions`, and creates the Redis active key (5s TTL) and shadow metadata key `session_meta:cam:class` (1h TTL).
    *   **UPDATE**: If the active key exists, extends its 5s TTL, updates the shadow metadata JSON, and inserts a child frame record into PostgreSQL `detection_frames`.
    *   **END**: Upon active key expiry, the Go Redis keyspace listener catches the event, retrieves the session metadata from the surviving shadow key, calculates the final duration, updates the Postgres parent session record to `"closed"`, and deletes the metadata key.

---

### Dashboard (`frontend/dashboard/`)

**Role:** Operations control room. Standalone CDN React (no bundler).

*   **Prop-Driven Sync**: Sub-tabs (`LiveFootage` and `SentinelOn`) are driven by parent state props instead of legacy mutable globals, allowing instantaneous camera grid updates.
*   **Responsive Overlays**: Bounding boxes are drawn inside `<DetectionOverlay>` by translating raw database percentages (0-100%) dynamically to absolute CSS bounds.

---

## Message Schemas

### FrameMessage (ingestion → inference)
```json
{
  "camera_id": "SIM-01",
  "timestamp": 1718400000.123,
  "frame_data": "<JPEG bytes base64-encoded in transport>",
  "width": 640,
  "height": 640,
  "frame_seq": 42
}
```

### DetectionEvent (inference → all consumers)
```json
{
  "event_id": "550e8400-e29b-41d4-a716-446655440000",
  "camera_id": "SIM-01",
  "timestamp": 1718400000.456,
  "detections": [
    {
      "class_name": "person",
      "confidence": 0.87,
      "bbox": {"x": 100, "y": 80, "w": 60, "h": 140},
      "track_id": 1
    }
  ],
  "situations": ["ppe_violation"],
  "frame_data": "<Base64 JPEG bytes for Archiver>",
  "frame_path": "sentinel-frames/SIM-01/frame_42.jpg"
}
```

---

## RabbitMQ Topology

Exchange: `sentinel` (topic type, durable)

| Queue | Binding key | Consumer service |
|---|---|---|
| `inference.frames` | `frames.sampled.*` | Python Inference |
| `api.events` | `events.detection` | API WebSocket |
| `alerting.events` | `events.detection` | Alerting |
| `archiver.events` | `events.detection` | Archiver (Session Manager) |
| `stream-cameraID-xxxx` | `frames.full.<camera_id>` | API MJPEG Stream |

---

## Database Schema

**Engine:** TimescaleDB on PostgreSQL 16

Migrations: `migrations/001_initial.sql`, `migrations/003_event_sessions.sql`

#### `event_sessions` (Parent Table)
Tracks unique, continuous alert incidents (e.g., a single 25-second crowd event).

#### `detection_frames` (Child Hypertable)
Time-series partition (1-day chunks) logging raw bounding-box coordinates for every frame inside an active event session, enabling precise **Incident Playback** reconstruction.

**Hypertables (time-series):**
- `events(occurred_at)` — 90-day retention policy
- `stream_health(recorded_at)` — 30-day retention policy

**Key tables:**
| Table | Description |
|---|---|
| `cameras` | Camera registry: name, RTSP URL, location, status |
| `zones` | Polygon-based detection zones per camera (JSONB) |
| `events` | Detection event archive (hypertable) |
| `alert_rules` | Configurable rules: event type, camera scope, confidence, cooldown |
| `alert_logs` | Dispatch audit trail |
| `clips` | MinIO clip/frame metadata |
| `users` | Operator accounts |
| `stream_health` | Per-camera FPS health snapshots (hypertable) |

---

## Frame Descaling

The `Sampler` in ingestion applies a configurable descale ratio (default 5:1).  
At 5 FPS camera input → 1 FPS forwarded to RabbitMQ.  
At 1,000 cameras × 1 FPS forwarded = 1,000 frames/second to the inference queue.

`FRAME_DESCALE_RATIO` controls this. SimSource always publishes at `SIM_FPS` directly.

---

## Technology Stack

| Component | Technology |
|---|---|
| Services | Go 1.23, single module (`github.com/hanyaa/sentinel-ai`) |
| Message bus | RabbitMQ 3.13, `amqp091-go` v1.10 |
| Database | TimescaleDB (PostgreSQL 16) |
| Object storage | MinIO (S3-compatible API) |
| Container runtime | Docker Compose (dev), Kubernetes-ready (production) |
| Service base images | `golang:1.23-alpine` (build) → `distroless/static-debian12` (runtime) |
| Dashboard | React 18.3.1, Babel 7.29, nginx 1.27 |
| Observability | Prometheus + Grafana |

---

## Production Scaling Targets

| Metric | Target |
|---|---|
| Camera streams | 1,000 |
| Source FPS per camera | 5 FPS |
| Forwarded to inference | 1 FPS per camera (5:1 descale) |
| Aggregate inference throughput | 1,000 frames/sec |
| GPU | NVIDIA RTX 5090 or equivalent, TensorRT FP16 |
| Ingestion replicas | ~20 (50 cameras each) |
| Inference replicas | GPU-count dependent |
