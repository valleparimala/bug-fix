# Sentinel AI

## About the Project
Sentinel-AI is a real-time smart CCTV analytics and monitoring platform designed for security operations. The system ingests live RTSP camera feeds (or simulated streams), samples frames, applies deep-learning inference models (YOLO), aggregates and analyzes detections into temporal events, and broadcasts these events to an interactive control room dashboard.

### High-Level Data Flow
1. **Edge (C++):** `sentinel_edge` pulls every camera stream itself (libav), skips static frames, runs detection / plate / OCR models and publishes events to RabbitMQ (`events.detection`). It also publishes a downscaled live view (`frames.full.<camera_id>`). If a camera has an `ai_rtsp_url`, the AI reads that low-resolution sub-stream while the dashboard keeps the main stream.
2. **Archiver:** A Go service runs a Redis-backed session state machine, writes sessions (`event_sessions`) and gate/plate logs (`vehicle_sessions`) to PostgreSQL, and saves snapshot JPEGs to local disk (`/media/snapshots`).
3. **API Service:** A Go service exposes REST endpoints for cameras (including ONVIF discovery), events and vehicle sessions, and serves the live view as MJPEG (`/api/cameras/{id}/stream`).
4. **Dashboard:** A React single-page app served by nginx. nginx also serves `/media/` (snapshots, read-only). A snapshot older than `SNAPSHOT_RETENTION_DAYS` (default 7) is deleted and shows "Image expired".

There is no object storage, no alerting service and no Python at runtime.

---
## System Details Report

The system was developed and benchmarked on a high-throughput, GPU-accelerated workstation with the following specifications. 

#### Hardware Information:
- **Hardware Model:**                              Micro-Star International Co., Ltd. MS-7E06
- **Memory:**                                      64.0 GiB RAM
- **Processor:**                                   13th Gen Intel® Core™ i9-13900K × 32
- **Graphics (Primary):**                          NVIDIA GeForce RTX™ 4090 (24GB VRAM)
- **Graphics (Integrated):**                       Intel Corporation Raptor Lake-S GT1 [UHD Graphics 770]
- **Disk Capacity:**                               3.0 TB NVMe SSD

#### Host Operating System:
- **OS Name:**                                     Ubuntu 24.04.4 LTS
- **OS Type:**                                     64-bit
- **GNOME Version:**                               46
- **Windowing System:**                            X11
- **Kernel Version:**                              Linux 6.17.0-35-generic
- **Firmware Version:**                            A.70

#### Host Driver & CUDA Specifications (RTX 4090)

- **NVIDIA Graphics Driver**: 595.71.05
- **CUDA Runtime Version**: 13.2 (Supported by the Driver)
- **CUDA Toolkit (Host)**: 13.0.2 (Bindings 13.3.1)

#### System Compilers & Runtime Engines
- **Python Interpreter**: 3.12.13 (Conda runtime)
- **Docker Daemon**: 29.6.1
- **Docker Compose**: v5.1.3

---

## Technical Stack & Version Matrix

| Dependency | Component / Version | Role / Notes |
| :--- | :--- | :--- |
| **Go** | `1.24` | Backend services (`api`, `archiver`) |
| **C++** | `cpp/` | `sentinel_edge`: decode, motion gate, inference (OpenVINO / RKNN), tracking, plate OCR |
| **Python** | `3.10+` | Optional: offline model export / test-data tooling (`cpp/tools`) |
| **PostgreSQL** | `16-alpine` | Camera catalog, event sessions, vehicle sessions (`shared_buffers=128MB`, `max_connections=30`) |
| **RabbitMQ** | `3.13-alpine` | Message broker (no management plugin) |
| **Redis** | `7-alpine` | Session state machine, debounce tracking, expiry timers |
| **Snapshots** | local disk | `/media/snapshots`, mount an SSD/USB drive here on the Pi |
| **React** | `18.3.1` | Dashboard UI with live-stream grids and analytics |

---

## Setup & Execution Guide

Everything runs in Docker Compose: the Go services, the C++ edge service, PostgreSQL, RabbitMQ, Redis and the dashboard. The target deployment is a Raspberry Pi; snapshots live in `/media/snapshots` (use a USB/SSD drive for client deployments, not the SD card).

### Prerequisites
* Docker and Docker Compose
* Python 3.10+ only for the offline model export

---

### Step 1: Clone and Configure Environment Variables
```bash
git clone -b demo https://github.com/Hanyaa-Technologies/SENTINEL-AI---CCTV-INTELLIGENCE.git
cd SENTINEL-AI---CCTV-INTELLIGENCE
```


Copy the example environment configuration to establish fallback credentials across the Go, C++ and SQL services.

```bash
cp .env.example .env
```

---

### Step 2: Build and Run the C++ Inference (Edge) Service

Inference runs as a single C++ service (`cpp/`): it reads the camera streams itself (libav, optional hardware decode), skips static frames, runs the detection / plate / OCR models and publishes events to RabbitMQ (and optionally MQTT). There is no Python in the runtime.

1. Download the model weights from **GitHub Releases** into `cpp/weights/` (see `cpp/docs/MIGRATION_PHASES.md`).
2. Build the toolchain image and convert the weights to ONNX (once). Everything runs in Docker; the helper has a bash entry point for Linux and macOS and a PowerShell one for Windows:

```bash
# Linux and macOS (Intel or Apple Silicon)
cpp/scripts/dev.sh image         # C++ toolchain image
cpp/scripts/dev.sh tools-image   # offline Python/Paddle converter image
cpp/scripts/dev.sh export        # writes cpp/models/*.onnx
```
```powershell
# Windows (PowerShell)
cpp\scripts\dev.ps1 image; cpp\scripts\dev.ps1 tools-image; cpp\scripts\dev.ps1 export
```
Prerequisites, Apple Silicon notes and troubleshooting (for example `Permission denied` when a `.ps1` is run from bash): `cpp/docs/BUILDING.md`.

3. Add your cameras in the dashboard (RTSP or ONVIF), or set `SENTINEL_CAMERAS` on the `edge` service in `infra/docker/docker-compose.yml`.
4. Start the stack (Step 3). Set `LOG_LEVEL=debug` on the `edge` service for per-frame detail when debugging.

*Rockchip NPU (RK3588) and ARM64 images: see `cpp/docs/CUTOVER.md`.*

---

### Step 3: Spin Up Infrastructure Containers
Start the central services and dashboard:

```bash
cd infra/docker
docker compose build # For first time or to apply development changes
docker compose up
```
Access the system by loading `http://localhost:5173` in a web browser.

*Note: Use `docker compose down` to shut down docker services*

---

## Port Map & Service Directory

| Port | Service | Access Endpoint | Note |
| :--- | :--- | :--- | :--- |
| **5173** | React - Nginx Webpage | `http://localhost:5173` | Dashboard, also serves `/media/` snapshots |
| **8000** | Go API Server | `http://localhost:8000` | REST API and MJPEG live view |
| **5432** | PostgreSQL | `localhost:5432` | `sentinel` / `sentinel_dev_password` |
| **6379** | Redis Server | `localhost:6379` | Session state and expiry timers |
| **5672** | RabbitMQ (AMQP) | `localhost:5672` | `sentinel` / `sentinel_dev_password` |

---

## Cameras: Hikvision and Dahua (ONVIF)

ONVIF discovery returns one profile per stream. The API groups profiles by channel (Dahua `channel=N&subtype=S`, Hikvision `/Streaming/Channels/<N><SS>`), stores the highest-resolution stream as `rtsp_url` (dashboard viewing) and the lowest as `ai_rtsp_url` (AI). When resolution is not reported, the Hikvision `101` / `102` convention is used. Set `EDGE_AI_SUBSTREAM=false` to make the AI use `rtsp_url` anyway.

## Snapshot Storage

The archiver writes `/media/snapshots/<camera>_<session>.jpg` and stores the path in `event_sessions.thumbnail_key`. The API returns it as `snapshot_url`. `SNAPSHOT_RETENTION_DAYS` (default 7) and `SNAPSHOT_CLEANUP_INTERVAL_HOURS` (default 24) control cleanup. Deleting a camera never deletes its source video from `/videos`.

## Database

Fresh installs create four tables: `cameras`, `event_sessions`, `vehicle_sessions` and the indexes in `migrations/002_indexes.sql`. Init scripts run only on an empty volume; for a schema change run `docker compose down -v`.

---

## AI Detection Classes & System Taxonomy

The system leverages multiple specialized models to classify incoming bounding boxes. Detection categories are produced by the C++ edge service and normalized inside `data.jsx` to be translated for UI:

*   **Person (`person`):** Standard telemetry detection (YOLO class `person`).
*   **Vehicle (`vehicle`):** Grouped vehicle classes (`car`, `truck`, `bus`, `motorcycle`, `bicycle`).
*   **Animal (`animal`):** Grouped wildlife classes (`bird`, `cat`, `dog`, `horse`, `sheep`, `cow`, `elephant`, `bear`, `zebra`, `giraffe`).
*   **Crowd Detected (`crowd`):** Automated spatial grouping triggered when the headcount in a specific camera zone exceeds `NUM_PEOPLE_CROWD`.
*   **Fire / Smoke (`fire` / `smoke`):** Specialized fire and smoke safety classifications.
*   **Violence Detected (`fight`):** Anomaly alerts mapped directly from physical violence detection models.
*   **PPE Violation (`ppe-violation`):** Safety gear violations (`NO-Safety Vest`, `NO-Mask`, `NO-Hardhat`).

---

## Adding a New Detection Category (Developer Guide)

To introduce a new object or incident category (e.g., `intrusion`) into the Sentinel-AI pipeline, you must update the configuration mapping in three core areas: the C++ edge service, the Go Archiver Service, and the React Dashboard Taxonomy.

Follow this step-by-step checklist to ensure correct integration:

#### Step 1: Update the C++ Inference Service (`cpp/`)

The vehicle class names the detector can output are mapped in `cpp/src/pipeline/AlprPipeline.cpp` (`kVehicleClassNames`) and grouped by size in `cpp/src/alpr/VehicleRegistry.cpp`. Add the new category there (and to the model labels), then rebuild with `cpp/scripts/dev.ps1 test`.

#### Step 2: Configure Severity in the Go Archiver (`internal/archiver/helpers.go`)

The Archiver service must know how to prioritize the incoming category when evaluating database sessions.

1. **Set Severity Mapping:**
   Locate the `classifySeverity` function. Add your normalized category key to the corresponding case statement to determine its severity tier (`SeverityCritical`, `SeverityWarning`, or `SeverityLow`):
   ```go
   func classifySeverity(situations []models.SituationLabel) models.Severity {
       for _, s := range situations {
           switch s {
           case "fire", "fight", "intrusion": // Added 'intrusion' to Critical alerts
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
   *Note: Ensure your category does not violate database constraints. Standard database constraints allow only `low`, `warning`, and `critical` severity tags inside the `event_sessions` table.*

#### Step 3: Define Visual Taxonomy in the Frontend (`frontend/dashboard/data.jsx`)

The dashboard must know how to render the new category visually (hex colors, emojis, names, and filters).

1. **Extend the Master Taxonomy Registry:**
   Locate the `window.INCIDENT_TAXONOMY` dictionary. Add a configuration entry for your new normalized key:
   ```javascript
   window.INCIDENT_TAXONOMY = {
     // Existing taxonomies...
     intrusion: {
       label: 'Intrusion Detected',    // Display name on UI widgets
       short: 'INT',                   // 3-letter shorthand for legends/charts
       emoji: '🚨',                    // Emoji displayed on bounding box canvas overlays
       hex: '#f43f5e',                 // Color used for bounding borders and glows (rose-500)
       icon: 'shield',                 // Icon associated with UI lists
       severity: 'critical',           // Severity priority tier
       yolo_classes: ['intrusion-zone', 'unauthorized-area'] // Mapped YOLO class strings
     }
   };
   ```

#### Step 4: Verify Database Constraints

   *(If you use standard severities, this step can be skipped entirely.)*

If you introduce a brand-new severity level (other than `low`, `warning`, or `critical`) or status tag (other than `active`, `cooling_down`, or `closed`), you must update the **database** check constraints.

1. **Modify database constraints inside PostgreSQL (`migrations/001_initial.sql`):**
   ```sql
   ALTER TABLE event_sessions 
   DROP CONSTRAINT event_sessions_severity_check,
   ADD CONSTRAINT event_sessions_severity_check 
   CHECK (severity IN ('low', 'warning', 'critical', 'your_new_severity'));
   ```

---

## Project Structure Diagram

```
Sentinel AI
├── cmd
│   ├── api                      # REST API server entry point
│   └── archiver                 # Session state machine + snapshot writer
├── cpp                          # sentinel_edge: decode, inference, tracking, OCR (src, tests, docker, docs)
├── frontend
│   └── dashboard                # React single-page app (+ nginx config)
├── infra
│   ├── docker                   # Docker Compose files
│   └── monitoring               # Not deployed
├── internal
│   ├── api                      # HTTP handlers, router (cameras, ONVIF, events, MJPEG stream)
│   ├── archiver                 # Redis state manager, DB writes, snapshot cleaner
│   ├── broker                   # RabbitMQ wrappers
│   ├── config                   # Environment loader
│   ├── db                       # PostgreSQL pool and repositories
│   └── models
├── media                        # Snapshots (mounted at /media)
├── migrations                   # 001_initial.sql, 002_indexes.sql
├── videos                       # Test video files used as simulated cameras
└── .env.example
```

---

## Current Status & Outstanding Work

- **No authentication:** the API has no auth. Add it before exposing the device outside a trusted network.
- **ONVIF:** discovery uses raw SOAP on port 80 and has been unit-tested, but not yet against a real Hikvision or Dahua NVR.
- **Browser stream limit:** about 6 parallel MJPEG streams per browser (HTTP/1.1 connection limit). Move to HTTP/2, WebRTC or WebSockets to lift it.
- **`ai_rtsp_url` in the UI:** it can be set through the API; the dashboard has no field for it yet.
- **Observability:** Prometheus / Grafana configs exist but are not deployed.
