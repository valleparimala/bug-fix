# Sentinel AI

## About the Project
Sentinel-AI is a real-time CCTV analytics platform for vehicle and number-plate monitoring (ALPR). It reads
live RTSP camera feeds (or video files that stand in for cameras), detects and tracks vehicles, reads their
licence plates, turns the results into events and shows them, with a live camera view, on a control-room
dashboard.

The AI and video path is written in **C++** (branch `cpp-on-pi-optimization`). It replaced the earlier Python
inference worker and the Go ingestion service: each camera is now pulled and decoded **once**, in one process.

### High-Level Data Flow
1. **Edge service (C++, `cpp/`):** reads each camera itself with libav (FFmpeg libraries), scales frames to
   1280x720, drops still frames with a motion gate, and runs the AI on 5 frames per second per camera:
   vehicle detector, ByteTrack tracking, plate detector, OCR and plate voting. It publishes:
   * events to RabbitMQ `events.detection` (vehicles, locked plates, a JPEG snapshot), and optionally to MQTT;
   * the dashboard live view to RabbitMQ `frames.full.<camera>` (10 fps, 1280x720 JPEG).
2. **Archiver (Go):** consumes the events, tracks vehicle sessions in Redis, writes sessions, plates and the
   entry / exit ledger to TimescaleDB, and saves one snapshot per incident to MinIO.
3. **API (Go):** REST endpoints for cameras (including ONVIF discovery), events, alerts and settings; streams
   the live view to the browser as MJPEG (`/api/cameras/{id}/stream`); WebSocket hub for live events. The
   edge service polls its camera list from here every 5 seconds.
4. **Dashboard (React):** live camera grid, event timeline, vehicle entry / exit and notifications.

An architecture diagram is in `docs_cpp_migration/architecture.png`; the detailed design is in
`cpp/docs/DESIGN.md`.

---

## Technical Stack & Version Matrix

| Dependency | Component / Version | Role / Notes |
| :--- | :--- | :--- |
| **C++** | C++17, GCC (Ubuntu 24.04 toolchain image) | Edge service: decoding, motion gate, AI pipeline, events, live view |
| **OpenVINO** | 2025.3 | Model runtime on x86 CPUs (Intel / AMD), `.onnx` models |
| **RKNN** | Rockchip runtime | Model runtime on the RK3588 NPU, `.rknn` models (optional build) |
| **OpenCV / libav** | Ubuntu 24.04 packages | Image processing / video decoding (software by default, optional GPU decode) |
| **Models** | Paddle-trained vehicle detector, plate detector, OCR | Exported to ONNX / RKNN by `cpp/scripts/export_models.sh`; weights in **GitHub Releases** |
| **Go** | `1.24` | Backend services: `api`, `archiver` (`alerting` not implemented) |
| **PostgreSQL** | TimescaleDB (PG16) | Event sessions, plates, metadata, time-series data |
| **RabbitMQ** | `3.13-management` | Message bus: events and live view |
| **Redis** | `7-alpine` | Session state, debounce and expiry timers |
| **MinIO** | `latest` | S3-compatible storage for event snapshots |
| **React** | `18.3.1` | Dashboard |
| **Python** | `3.10+`, offline only | Model export and test-data tools (`cpp/tools`); not part of the running system |

---

## Setup & Execution Guide

Everything runs in **Docker**: the only things to install are Git and Docker (Docker Desktop on Windows and
macOS, Docker Engine on Linux). No Python or C++ compiler is needed on the host.

### Step 1: Clone and configure
```bash
git clone -b cpp-on-pi-optimization https://github.com/Hanyaa-Technologies/SENTINEL-AI---CCTV-INTELLIGENCE.git
cd SENTINEL-AI---CCTV-INTELLIGENCE
cp .env.example .env
```

### Step 2: Build the C++ toolchain and the models (once)
1. Download the model weights from **GitHub Releases** into `cpp/weights/stage1_vehicle` and
   `cpp/weights/stage2_plate` (see `cpp/docs/BUILDING.md`).
2. Build the toolchain images and convert the weights to ONNX:

```bash
# Linux and macOS (Intel or Apple Silicon)
cpp/scripts/dev.sh image         # C++ toolchain image
cpp/scripts/dev.sh tools-image   # offline Python/Paddle converter image
cpp/scripts/dev.sh export        # writes cpp/models/*.onnx
cpp/scripts/dev.sh test          # optional: build and run all tests
```
```powershell
# Windows (PowerShell)
cpp\scripts\dev.ps1 image; cpp\scripts\dev.ps1 tools-image; cpp\scripts\dev.ps1 export
cpp\scripts\dev.ps1 test         # optional
```
Prerequisites, Apple Silicon notes and troubleshooting (for example `Permission denied` when a `.ps1` is run
from bash): `cpp/docs/BUILDING.md`. Run `dev.ps1` only from PowerShell and `dev.sh` only from bash.

### Step 3: Start the stack
```bash
docker compose -f infra/docker/docker-compose.yml up -d --build --remove-orphans
```
Open `http://localhost:5173` and add cameras (RTSP or ONVIF), or upload a video file. `--remove-orphans` removes
containers left over from older versions (such as the removed Go ingestion service).

Optional:
* NVIDIA GPU video decoding: add `-f infra/docker/docker-compose.gpu.yml` and set `EDGE_HWACCEL=auto`.
* MQTT output: `-f infra/docker/docker-compose.mqtt.yml`.
* Rockchip RK3588 (NPU) and ARM64 images: `cpp/docs/CUTOVER.md`.

Stop with `docker compose -f infra/docker/docker-compose.yml stop` (keeps all data) or `down`.

Rebuilds are incremental: after a change, the edge recompiles only the changed C++ files, and the Go
services recompile only changed packages. A C++ change does not rebuild the Go images, and the reverse
also holds. If a build ever behaves oddly, clear these build caches with
`docker builder prune --filter type=exec.cachemount` and build again.

**Without building (ready images).** On every push to `cpp-on-pi-optimization`, CI
([.github/workflows/images.yml](.github/workflows/images.yml)) builds all images for x86 and ARM64
and publishes them to GitHub Container Registry. A machine can pull them instead of building:
```bash
docker login ghcr.io          # once: GitHub user + a token with read:packages
cd infra/docker
docker compose -f docker-compose.yml -f docker-compose.registry.yml pull
docker compose -f docker-compose.yml -f docker-compose.registry.yml up -d
```
Docker picks the variant matching the machine's CPU. Set `SENTINEL_TAG=sha-<commit>` to run, or roll
back to, a specific build. The ARM64 edge image targets Rockchip RK3588 boards (NPU, `.rknn` models;
see `cpp/docs/CUTOVER.md`).

### Step 4: Check that it works
```bash
docker ps                                   # edge, api, archiver, dashboard, rabbitmq, postgres, redis, minio
docker logs -f sentinel-ai-edge             # Ctrl+C to leave
docker stats sentinel-ai-edge --no-stream   # CPU and memory
```
Every edge log line reads `time | LEVEL | SENTINELAI | Class | message | fields`, for example:
```
2026-10-29T18:09:44.937Z | INFO  | SENTINELAI | PlateReader     | plate locked | camera=cam1 plate=AP29BX2586 reads=16
```
Filter by class with `docker logs sentinel-ai-edge 2>&1 | grep "| PlateReader"` (Windows: `Select-String "PlateReader"`),
or by level with `grep "| ERROR"`. Set `LOG_FORMAT=json` for one JSON object per line instead.

In the edge log:
* `camera connected` for each camera;
* `[STATS] in=… proc=…` every second: `proc` close to `in` means the AI keeps up;
* `stats: … dropped=… stream_lag_ms=…` every 30 s: `dropped` near 0 and `stream_lag_ms` near 0 are healthy;
* `preview: fps=…` every 30 s: the live view rate (10 by default).

Set `LOG_LEVEL=debug` on the `edge` service for per-frame detail.

---

## Key Edge-Service Settings (`.env`)

| Variable | Default | Meaning |
| :--- | :--- | :--- |
| `EDGE_TARGET_FPS` | `5` | Frames per second per camera sent to the AI |
| `EDGE_PREVIEW_FPS` | `10` | Live-view pictures per second per camera (0 = off) |
| `EDGE_PREVIEW_WIDTH` | `1280` | Live-view picture width (1280 = 720p) |
| `EDGE_PREVIEW_JPEG_QUALITY` | `80` | Live-view JPEG quality |
| `EDGE_AI_SUBSTREAM` | on | Read the camera's low-resolution sub-stream for the AI |
| `EDGE_MOTION_GATE` | on | Skip frames where nothing moves |
| `EDGE_HWACCEL` | empty (software) | `auto`, `cuda`, `vaapi`, `qsv` for GPU decoding. Do not write `false` |
| `CPU_THREADS` | `4` | CPU threads used by the models |
| `FRAME_WIDTH` / `FRAME_HEIGHT` | `1280` / `720` | Size of the frames the AI analyses |
| `SENTINEL_CAMERAS` | empty | Fixed camera list (JSON) instead of the API |
| `LOG_LEVEL` / `LOG_FORMAT` | `info` / `text` | Log detail (`debug` for per-frame detail) and line format (`json` for log tools) |
| `CONF_VEHICLE`, `CONF_PLATE`, `OCR_MIN_CONF`, `PLATE_LOCK_SCORE` | see `.env.example` | Detection and plate thresholds |
| `CONF_VEHICLE_TRACK` | `0.10` | Weaker vehicle boxes that only keep an existing track alive (a car behind a barrier) |
| `PUBLISH_MATURE_ONLY` | `true` | Events carry only vehicles older than 1.5 s or with a locked plate (no ghost sessions) |

All settings are listed in `.env.example` and `cpp/src/edge/include/EdgeConfig.h`.

---

## Port Map & Service Directory

| Port | Service | Access Endpoint | Note |
| :--- | :--- | :--- | :--- |
| **5173** | React dashboard (Nginx) | `http://localhost:5173` | Control room |
| **8000** | Go API server | `http://localhost:8000` | REST, WebSocket (`/ws/events`), live stream (`/api/cameras/{id}/stream`) |
| **15672** | RabbitMQ management | `http://localhost:15672` | Queues and exchanges (user `sentinel`) |
| **5672** | RabbitMQ AMQP | `localhost:5672` | Broker |
| **9000** | MinIO S3 API | `http://localhost:9000` | Snapshot storage and download links |
| **9001** | MinIO web console | `http://localhost:9001` | Storage browser |
| **5432** | TimescaleDB (PostgreSQL) | `localhost:5432` | Main database |
| **6379** | Redis | `localhost:6379` | Session state |

The edge service has no port: it only connects out (cameras, RabbitMQ, the API).

---

## Service Credentials (development defaults)

| Port | Service | Credentials |
| :--- | :--- | :--- |
| **15672** | RabbitMQ management | sentinel : sentinel_dev_password |
| **9001** | MinIO web console | sentinel : sentinel_dev_password |
| **5432** | TimescaleDB (PostgreSQL) | sentinel : sentinel_dev_password |

Change these for any real installation.

---

## Detection Classes

The vehicle detector outputs 15 vehicle categories (`cpp/src/pipeline/include/VehicleClasses.h`):
`car`, `suv`, `van`, `bus`, `motorcycle`, `truck`, `pickup_truck`, `machinery_vehicle`, `sports_car`,
`scooter`, `tricycle`, `fire_truck`, `heavy_truck`, `ambulance`, `rickshaw`.

For each tracked vehicle the edge service reads the plate, corrects it with Indian plate rules
(`cpp/src/alpr/`) and locks it once enough reads agree. Events carry the vehicle category as the situation,
a stable vehicle id, the bounding box and, once locked, the licence plate.

The earlier Python version also detected people, fire, smoke, fights, crowds and PPE; those models are not
part of the C++ service. The dashboard and archiver still contain their taxonomy entries.

---

## Adding a New Vehicle Category (Developer Guide)

#### Step 1: C++ edge service
Add the class name to `kVehicleClassNames` in `cpp/src/pipeline/include/VehicleClasses.h` in the model's
class order (and to `is_tall_vehicle` if it is a large vehicle). The model must be trained to output it.
Rebuild and test with `cpp/scripts/dev.sh test` (Windows: `cpp\scripts\dev.ps1 test`).

#### Step 2: Severity in the Go archiver (`internal/archiver/helpers.go`)
`classifySeverity` maps situation names to `SeverityCritical`, `SeverityWarning` or `SeverityLow`. The vehicle
category names are not listed there today, so vehicle events get the default (`warning`). Add a case if a
category needs a different severity:
```go
case "fire_truck", "ambulance":
    return models.SeverityCritical
```
Only `low`, `warning` and `critical` are allowed by the `event_sessions` table.

#### Step 3: Dashboard taxonomy (`frontend/dashboard/data.jsx`)
Add or extend the entry in `window.INCIDENT_TAXONOMY` (label, short code, emoji, colour, icon, severity, and the
class names it covers in `yolo_classes`) so the dashboard can label and colour it.

#### Step 4: Database constraints
Only needed for a new severity or status value: update the check constraints in `migrations/001_initial.sql`.

---

## Project Structure

```
Sentinel AI
├── cmd
│   ├── api                      # REST API, WebSocket and live-stream server
│   ├── archiver                 # Event sessions, plates and snapshot storage
│   └── alerting                 # NOT IMPLEMENTED
├── cpp                          # C++ edge service
│   ├── apps                     # sentinel_edge (camera service), sentinel_worker (queue variant)
│   ├── src                      # one folder per module, each with include/ (.h) and src/ (.cpp):
│   │   ├── interfaces           #   all interfaces (header-only)
│   │   ├── core                 #   config, logging, bounded queue, shutdown
│   │   ├── ingest               #   FfmpegSource (libav), MotionGate
│   │   ├── edge                 #   EdgeService, CameraReader, FramePreview, sinks/, directory/
│   │   ├── infer                #   model engines, BackendRegistry, backends/ (OpenVINO, RKNN)
│   │   ├── pipeline             #   AlprPipeline, VehicleTracker, PlateReader
│   │   ├── alpr                 #   plate rules, voter, vehicle registry
│   │   ├── vision               #   NMS, ByteTrack, Kalman filter
│   │   ├── events               #   event JSON
│   │   └── worker               #   RabbitMQ transport, queue worker
│   ├── tests                    # unit, golden and end-to-end tests
│   ├── docker                   # dev, edge, worker and ARM64 Dockerfiles
│   ├── scripts                  # dev.sh / dev.ps1 helpers, model export
│   └── docs                     # DESIGN, BUILDING, CUTOVER, MIGRATION_PHASES, MISRA_DEVIATIONS
├── docs_cpp_migration           # migration slides, change report, architecture diagram
├── docs_current                 # service documentation
├── frontend
│   └── dashboard                # React app
├── infra
│   ├── docker                   # docker-compose.yml (+ gpu, mqtt, cpp-worker, review overrides)
│   └── monitoring               # Prometheus / Grafana config, NOT DEPLOYED
├── internal
│   ├── api                      # HTTP handlers, middleware, WebSockets, router
│   ├── archiver                 # Redis session state and database writes
│   ├── broker                   # RabbitMQ publisher and consumer
│   ├── config                   # Environment loader
│   ├── db                       # TimescaleDB pool and repositories
│   ├── models                   # Shared data types
│   └── storage                  # MinIO client
├── migrations                   # Database schema, hypertables, retention
├── videos                       # Sample videos (mounted into the containers)
└── .env.example                 # All settings with defaults
```

---

## Performance (measured, laptop, CPU inference, one 1080p30 camera)

| | Python worker (old) | C++ edge service |
| :--- | :--- | :--- |
| Memory | about 1,088 MiB | about 340-460 MiB |
| CPU | about 396% of one core, fell behind | about 170-230% of one core, keeps up |
| Go ingestion next to it | about 365 MiB-1.5 GiB, 60-120% CPU | removed |

The models dominate the CPU. One inference thread analyses about 5-9 frames per second in total, so two or
more busy cameras start dropping AI frames (watch `dropped=` in the log). Figures depend on the machine and
the scene; measure on the target hardware.

---

## Current Status & Outstanding Work

### Done
* C++ edge service replaces the Python inference worker and the Go ingestion (one decode per camera).
* Live view at 10 fps / 720p from the edge service.
* SOLID structure (interfaces, one class per file), RAII, MISRA-oriented static analysis (not a formal
  MISRA compliance claim), sanitizer and thread-sanitizer runs, golden tests against the original Python.

### Outstanding
* **AI throughput:** one inference thread; with two or more busy cameras frames are dropped and plate reads
  get fewer chances. Next steps: OpenVINO throughput settings, more threads or parallel workers, INT8 models,
  or a GPU model backend (none yet).
* **Snapshot retention:** `FRAME_RETENTION_DAYS` is not applied, so snapshots in MinIO are never deleted.
  Options under discussion: a MinIO lifecycle rule, a local folder with cleanup, or SeaweedFS / Garage.
* **Security:** JWT validation is disabled in `internal/api/router.go` and the live stream endpoint is public;
  default passwords are in `.env.example`. Must be fixed before production.
* **Not yet tested:** live cameras over long periods (24-hour soak), the Intel N100 (VAAPI / QSV decoding) and
  the RK3588 board (NPU), plate accuracy on real footage.
* **Operations:** no health checks or resource limits for the edge, api and archiver containers; CI builds and
  tests but does not run the sanitizers or static analysis; `USE_GPU` is printed but not used by the C++ service.
* **Alerting service:** scaffolding only, not connected to SMTP; commented out in the compose file.
* **Observability:** Prometheus / Grafana configuration exists but is not deployed.
* **Dashboard:** limited to about 6 parallel camera streams by browser HTTP/1.1 connection limits (move to
  HTTP/2, WebRTC or WebSockets); settings changes are not pushed to running services; no "reset to defaults"
  button; spotlight view aspect ratio.
* **ONVIF:** discovery uses hand-written SOAP requests; a standard Go ONVIF client would be more robust.

---

## Further Documentation

| Document | Content |
| :--- | :--- |
| `cpp/docs/BUILDING.md` | Building on Windows, Linux and macOS |
| `cpp/docs/DESIGN.md` | Design rules, SOLID, code layout |
| `cpp/docs/CUTOVER.md` | Deployment checklist, ARM64 / RK3588 |
| `cpp/docs/MIGRATION_PHASES.md` | Migration history and measurements |
| `cpp/docs/MISRA_DEVIATIONS.md` | Static analysis profile and accepted deviations |
| `docs_cpp_migration/` | Change report (PDF), architecture and pipeline diagrams |
