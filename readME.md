# Sentinel AI

## About the Project
Sentinel-AI is a real-time CCTV analytics platform for vehicle and number-plate monitoring (ALPR). It reads
live RTSP camera feeds (or video files that stand in for cameras), detects and tracks vehicles, reads their
licence plates, turns the results into events and shows them, with a live camera view, on a control-room
dashboard.

The AI and video path is written in **C++** (branch `cpp-on-pi-optimization`). It replaced the earlier Python
inference worker and the Go ingestion service: each camera is now pulled and decoded **once**, in one process.

### High-Level Data Flow
1. **Edge (C++):** `sentinel_edge` pulls every camera stream itself (libav), skips static frames, runs detection / plate / OCR models and publishes events to RabbitMQ (`events.detection`). It also publishes a downscaled live view (`frames.full.<camera_id>`). The AI and the live view both read the camera's main stream (`rtsp_url`): the sub-stream is too small for plate OCR.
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

An architecture diagram is in `docs_cpp_migration/architecture.png`; the detailed design is in `cpp/docs/DESIGN.md`.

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

Everything runs in **Docker**: the Go services, the C++ edge service, PostgreSQL, RabbitMQ, Redis and the dashboard. The only things to install are Git and Docker (Docker Desktop on Windows and macOS, Docker Engine on Linux). No Python or C++ compiler is needed on the host. The target deployment is a Raspberry Pi; snapshots live in `/media/snapshots` (use a USB/SSD drive for client deployments, not the SD card).

### Step 1: Clone and configure
```bash
git clone -b cpp-on-pi-optimization https://github.com/Hanyaa-Technologies/EDGE-SENTINEL-AI.git
cd EDGE-SENTINEL-AI
cp .env.example .env
```

`DASHBOARD_MODE` in `.env.example` (the file the containers read) picks the dashboard layout: `gate` (default,
the client wallboard: Gate Monitor, Vehicles, Alerts, Settings, no live video) or `control-room` (live camera
grids, for development). The dashboard container reads it at start, so changing it needs only a restart of that
container; both run on 5173.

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
Open `http://localhost:5173`. In Settings › NVR, discover the NVR or camera over ONVIF (address as `host` or
`host:port`, its ONVIF account), switch on the cameras to monitor and give them their gate role; a camera without
ONVIF is added by RTSP URL through the API. Both paths, vendor ports, RTSP URLs and the camera settings the AI
needs (H.264, mains frequency, UPnP off) are in `docs_current/camera_onboarding.md`. The video upload and the
RTSP form exist only in the `control-room` layout. `--remove-orphans` removes containers left over from older
versions (such as the removed Go ingestion service).

Optional:
* NVIDIA GPU video decoding: add `-f infra/docker/docker-compose.gpu.yml` and set `EDGE_HWACCEL=auto`.
* MQTT output: `-f infra/docker/docker-compose.mqtt.yml`.
* Rockchip RK3588 (NPU) and ARM64 images: `cpp/docs/CUTOVER.md`.

Stop with `docker compose -f infra/docker/docker-compose.yml stop` (keeps all data) or `down`.

Rebuilds are incremental: after a change, the edge recompiles only the changed C++ files, and the Go
services recompile only changed packages. A C++ change does not rebuild the Go images, and the reverse
also holds. If a build ever behaves oddly, clear these build caches with
`docker builder prune --filter type=exec.cachemount` and build again.

**Sharing a build with testers.** Testers don't need to clone and build. Pack a ready-to-run build
(images, models, compose file, about 400 MB) into one file and send it:
```bash
tools/build-share/export_build.sh            # writes sentinel-build_<commit>_<date>.tar
```
The tester, on a Linux x86 machine with Docker, runs `tar -xf <file>`, then `./install.sh` inside the
folder: about 1 minute, and no git, compiler or model conversion. The tester then adds their cameras in
the dashboard. Installing a newer build the same way keeps their data. For comparison, a first build
from scratch takes about 35 minutes, 31 of them for the Python model-converter image.

### Step 4: Check that it works
```bash
docker ps                                   # edge, api, archiver, dashboard, rabbitmq, postgres, redis
docker logs -f sentinel-ai-edge             # Ctrl+C to leave
docker stats sentinel-ai-edge --no-stream   # CPU and memory
```
Every edge log line reads `time | LEVEL | SENTINELAI | Class | message | fields`, for example:
```
2026-10-29T18:09:44.937Z | INFO  | SENTINELAI | PlateReader     | plate locked | camera=cam1 vehicle=cam1_3c9e0a7b track=12 class=car plate=AP29BX2586 plate_status=locked score=1.71/0.80 votes=2/2 reads=16
```
Filter by class with `docker logs sentinel-ai-edge 2>&1 | grep "| PlateReader"` (Windows: `Select-String "PlateReader"`),
or by level with `grep "| ERROR"`. Set `LOG_FORMAT=json` for one JSON object per line instead.

In the edge log:
* `camera connected` for each camera;
* `[STATS] in=… proc=…` every second: `proc` close to `in` means the AI keeps up;
* `stats: … dropped=… stream_lag_ms=…` every 30 s: `dropped` near 0 and `stream_lag_ms` near 0 are healthy;
* `preview: fps=…` every 30 s: the live view rate while someone watches (10 by default); `live view paused: nobody is watching` when no dashboard shows the camera.

Plates: every line about a vehicle carries `plate=` and `plate_status=` (`none` no usable read yet, `voting` reads
collected but not locked, `locked`, `reverify` re-checking after a track change), plus `score=` / `votes=` (the plate's
vote against what a lock needs) and `reads=` (OCR attempts):
* `plate status`: a vehicle's vote starts, or another plate takes the lead (never once per frame);
* `plate locked` / `plate relocked`: the plate is reported from now on;
* `event published`: once per delivered event, `vehicles="<vehicle> <class> <plate or -> <plate_status>; …"`;
* `vehicle left`: once per vehicle when it is forgotten, with its final plate and status, `seconds=`, `frames=` and
  `published=yes|no`.

`docker logs sentinel-ai-edge 2>&1 | grep AP29BX2586` follows one plate from its first read to its departure, and
`grep cam1_3c9e0a7b` one vehicle (including the lines before its plate was read).

Set `LOG_LEVEL=debug` on the `edge` service for per-frame detail.

---

## Key Edge-Service Settings (`.env`)

| Variable | Default | Meaning |
| :--- | :--- | :--- |
| `EDGE_TARGET_FPS` | `5` | Frames per second per camera sent to the AI |
| `EDGE_PREVIEW_FPS` | `10` | Live-view pictures per second per camera (0 = off) |
| `EDGE_PREVIEW_IDLE_PROBE_SECONDS` | `2` | A camera nobody watches sends no live view (no JPEG work), only a test picture this often; opening it in the dashboard resumes the full rate within about this time. Log: `live view paused` / `resumed`; `0` = always send |
| `EDGE_PREVIEW_WIDTH` | `1280` | Live-view picture width (1280 = 720p) |
| `EDGE_PREVIEW_JPEG_QUALITY` | `80` | Live-view JPEG quality |
| `EDGE_AI_SUBSTREAM` | on (the compose file sets `off`) | Derive the camera's low-resolution sub-stream from `rtsp_url` for the AI. Keep it off: the sub-stream is too small to read plates |
| `EDGE_MOTION_GATE` | on | Skip frames where nothing moves |
| `EDGE_LOOP_FILES` / `EDGE_REALTIME_FILES` | on / on | A camera whose `rtsp_url` is a video file plays like a live camera: at its own speed, and again from the start when it ends |
| `EDGE_FILES_ONCE` | off | With `EDGE_LOOP_FILES=off`, stop the camera when the file ends (log: `camera finished: end of the video file`). Without it the end of the file counts as a dropped stream and the file is reopened after 5 s |
| `EDGE_HWACCEL` | empty (software) | `auto`, `cuda`, `vaapi`, `qsv` for GPU decoding. Do not write `false` |
| `CPU_THREADS` | `4` | CPU threads used by the models |
| `FRAME_WIDTH` / `FRAME_HEIGHT` | `1280` / `720` | Size of the frames the vehicle detector analyses |
| `EDGE_DETAIL_MAX_WIDTH` | `2560` | The plate is cropped for the OCR from the camera's own picture, up to this wide (0 = from the 1280x720 frame) |
| `PLATE_MIN_AGREEING_READS` | `2` | A plate locks only after the same text was read this many times (and reached `PLATE_LOCK_SCORE`) |
| `PLATE_CONSENSUS_MIN_READS` / `PLATE_CONSENSUS_MARGIN` | `0` (off) / `1.0` | When no read repeats exactly (one extra or missing character, a look-alike), the valid plate closest to all the vehicle's reads locks once the exact vote has stalled (this many reads were valid plates and none locked), this many reads are within 1 edit of it, every character has more than half the reads behind it, and it is clearly better than the next candidate. Log: `plate locked by consensus`; `0` = off |
| `PLATE_ATTEMPTS_BUDGET` / `PLATE_ATTEMPTS_SLOW_EVERY_N` / `PLATE_ATTEMPTS_RESET_GROWTH` | `10` / `5` / `1.5` | A vehicle whose plate is not locked runs the plate detector 10 times at full rate, then once every 5 frames; an approaching vehicle (box 1.5x larger) gets a new budget. Watch `skip(budget=)` in `[STATS]`; `0` = off |
| `PLATE_VALIDATE_STATE_CODE` / `PLATE_ALLOW_BH` | `true` / `true` | Reads with an impossible state code are dropped; Bharat series plates (`22BH1234AA`) are accepted |
| `PLATE_ONE_DIGIT_DISTRICT` / `PLATE_ONE_DIGIT_DISTRICT_STATES` | `true` / `DL` | Also read 1-digit districts (Delhi `DL1CAB1234`), only for the listed states, so a read of another state that dropped a district digit (`AP3HX3636`) stays rejected; a 2-digit district wins a tie |
| `PLATE_TWO_LINE_MAX_ASPECT` | `2.5` | Plate crops narrower than this may be two-line plates (motorcycles, autos): when the single-line reading is not a valid plate, also read as the two lines cut at the gap between them; a valid single-line reading is always kept. `two_line=` in `[STATS]`; `0` = off |
| `PLATE_CROP_PADDING` / `PLATE_CROP_PADDING_Y` | `0.05` / `0` | Picture kept around the plate box for the OCR, as a fraction of the box's width (each side) and height (above and below). Rows above and below the plate (bumper, grille) made the OCR misread and lock wrong plates; `PLATE_CROP_PADDING` alone sets both |
| `OCR_AFTER_LOCK_EVERY_N` | `0` | After a plate is locked, read it again every N frames (0 = never; locks are permanent) |
| `OCR_MIN_CROP_W` / `OCR_MIN_CROP_H` / `OCR_MIN_SHARPNESS` | `64` / `20` / `300` | A plate crop smaller or blurrier than this is not sent to the OCR (0 = off). Watch `skip(small=, blur=)` in the `[STATS]` line |
| `MAX_ACTIVE_CAMERAS` | `4` | Cameras switched on (analysed) at once; the API refuses more and the edge never reads more. `left_out=` in the stats line; `0` = no limit |
| `SENTINEL_CAMERAS` | empty | Fixed camera list (JSON) instead of the API |
| `LOG_LEVEL` / `LOG_FORMAT` | `info` / `text` | Log detail (`debug` for per-frame detail) and line format (`json` for log tools) |
| `CONF_VEHICLE`, `CONF_PLATE`, `OCR_MIN_CONF`, `PLATE_LOCK_SCORE` | see `.env.example` | Detection and plate thresholds |
| `TRACK_DETECTOR_CONF` | `0.2` | Weaker vehicle boxes that only keep an existing track alive (a car behind a barrier) |
| `TRACK_PAUSE_CREDIT_SEC` | `60` | A vehicle waiting at a barrier (camera quiet) keeps its identity this long |
| `EVENT_MIN_TRAVEL` | `0.05` | A vehicle without a plate is reported only after it has moved (drops parked ghosts and fixed objects) |
| `PUBLISH_MATURE_ONLY` | `true` | Events carry only vehicles older than 1.5 s or with a locked plate (no one-frame duplicate incidents) |
| `PARKED_AFTER_SEC` | `20` | A vehicle that stays put this long is parked; `0` = off. Log: `vehicle parked` / `vehicle moving again` |
| `PARKED_MAX_MOVE` / `PARKED_MAX_MOVE_BOX` | `0.01` / `0.10` | "Staying put": within 1% of the picture or 10% of the vehicle's own box size, whichever is larger (big vehicles close to the camera wobble more) |
| `PARKED_RESUME_MOVE` / `PARKED_RESUME_MOVE_BOX` | `0.03` / `0.30` | "Moving again": beyond 3% of the picture and 30% of its box size |
| `PARKED_OCR_MAX_ATTEMPTS` / `PARKED_OCR_INTERVAL_SEC` | `6` / `10` | A parked vehicle with a locked plate is not read again; an unlocked one gets this many tries, this far apart (then `plate_status=gave_up`) until it moves again |
| `PARKED_HEARTBEAT_SECONDS` | `25` | Repeat event of a parked vehicle (instead of every 3 s). Keep it under 30: the archiver merges repeat reads at the gates within 30 s |

All settings are listed in `.env.example` and `cpp/src/edge/include/EdgeConfig.h`.

**Vehicle Entry / Exit:** a plate has at most one "Inside" (OPEN) visit. Any entry-camera read of a vehicle
that is already inside, at any entry camera and however long after its entry, joins that visit; only an
exit-camera read ends it. The database enforces this (unique index created by the archiver at start-up;
"Inside" visits left twice by older builds keep the earliest and the later copies are marked `DUPLICATE` and
hidden). A "Prolonged" visit (no exit within `PROLONGED_AFTER_HOURS`) does not block a new entry: when the
vehicle comes back, it gets a new visit and the prolonged one stays under Review (its exit is never guessed).
Only a vehicle that has been standing at the entry camera all along stays on its prolonged visit. A camera's
gate role must be `general`, `entry` or `exit`; the API refuses anything else.

---

## Plate Regression Check (before enabling any plate-related change)

Unit tests use simulated OCR reads; they cannot show that a change turns real misreads into locked wrong plates. Every
change that can alter a plate, a vehicle identity or an event is therefore checked on real footage before it is switched
on in `.env.example`:

```bash
# baseline vs. a change, on the repository's own clips (videos/), exact mode
VARIANTS=$'baseline|\nmy-change|SOME_SETTING=value' tools/plate-regression/plate_regression.sh
# other clips: CLIPS=$'id|/videos/<file>\n...'
```

Each clip plays once with no frame dropped and the run waits until every frame is analysed, so the same build gives the
same plates every time (two baseline runs are identical). `summary.txt` lists every locked plate per variant and the
differences from the baseline; a change is enabled only when every difference is explained (for example a real plate
the baseline missed). Windows: keep the computer awake for the run (`tools/plate-regression/keep_awake.ps1`); a sleep
freezes the containers and spoils the results.

---

## Port Map & Service Directory

| Port | Service | Access Endpoint | Note |
| :--- | :--- | :--- | :--- |
| **5173** | React - Nginx Webpage | `http://localhost:5173` | Dashboard, also serves `/media/` snapshots |
| **8000** | Go API Server | `http://localhost:8000` | REST API and MJPEG live view |
| **5432** | PostgreSQL | `localhost:5432` | `sentinel` / `sentinel_dev_password` |
| **6379** | Redis Server | `localhost:6379` | Session state and expiry timers |
| **5672** | RabbitMQ (AMQP) | `localhost:5672` | `sentinel` / `sentinel_dev_password` |

The edge service has no port: it only connects out (cameras, RabbitMQ, the API).

---

## Gate Security Monitor (client wallboard)

`DASHBOARD_MODE=gate` in `.env.example` turns the same dashboard container into the client's wallboard: no live
video, a teal top bar with the tabs, the number of cameras monitored, date and time. Everything on it comes from the
gate ledger (`vehicle_sessions`, one open visit per plate, exits never invented) and the tracks the OCR left without
a plate. The bar says "3 cameras monitored" (switched on in Settings), not "online": nothing measures camera health yet (see Known gaps).

Deployment: `gate` is the committed default, so the client's device needs no change. The control-room layout
stays in the same image and is chosen by the same variable (`DASHBOARD_MODE=control-room` in `.env.example`,
then restart the `dashboard` container), so one build serves both. To look at both on a dev machine, run a
second container from the same image next to the compose one, e.g. with the compose stack on `control-room`:
`docker run -d -p 5174:80 -e DASHBOARD_MODE=gate -e Backend_Url=http://localhost:8000 -v $PWD/media:/media:ro sentinel-ai-dashboard:latest`
(control room on 5173, wallboard on 5174).

| Tab | What it shows | Data |
| :--- | :--- | :--- |
| **Gate Monitor** | The last identified vehicle (vehicle crop, ENTRY/EXIT, plate, time at the gate, details, read automatically or by operator; the newest ledger event, so a vehicle whose plate was not read waits in Review instead, and a strip above the photo counts those that passed since and opens Review), today's entries, exits, vehicles inside and the review count, the last ten entry/exit vehicles, and an event log (Today / All dates, plate search, event and camera filters, CSV export). | `/api/vehicle-sessions?since=<midnight>`, `?status=OPEN`, `?status=PROLONGED`, polled every 3 s |
| **Vehicles** | Every visit with entry/exit time and camera, status and photos; date range and status filters. | same list; the full bounded list while a date range is set |
| **Review** | *Unidentified*: tracks of the entry and exit cameras (not `general` ones) with a usable photo (3+ frames) but no plate; the operator types the plate (**Identify**, which runs the normal ledger: entry opens a visit, exit closes it; the card says beforehand what the ledger will do, e.g. "already inside since 09:24") or marks it **Not a vehicle** / **Already logged**. *Prolonged* and *No entry on file*: visits to look at, **Mark as reviewed**. Every button is locked until the operator's name is set; the API refuses anonymous actions. | `/api/events?unread=true`, `POST /api/events/{id}/identify`, `/dismiss`, `POST /api/vehicle-sessions/{id}/acknowledge` |
| **Alerts** | Only what the operator acts on: prolonged stays, exits without entry (and cameras with `status = offline`, which nothing sets today). Acknowledging one also clears it from Review. | built from the two lists above and `/api/cameras` |
| **Settings** | Operator name (saved in this browser, sent with every review action, stored on the record as `entry_read_by` / `exit_read_by` / `reviewed_by`) and the NVR list. | — |

Snapshots: the archiver keeps the frame on which the plate was first read (or the sharpest detection when no plate
is read) and its vehicle box (`entry_box` / `exit_box`, `metadata.snapshot_box`), so every photo on the wallboard is
the vehicle, not the whole scene. On the clips this gave 7 better / 8 equal / 0 worse photos out of 15; the unread
share was 3 of 17 tracks on the Gate IN clip (about 12 % of vehicles with a usable photo).

Schema: `migrations/003_snapshot_boxes.sql`, `004_review_columns.sql` and `005_track_links.sql` for fresh installs; the archiver also
adds the columns at start-up (`ADD COLUMN IF NOT EXISTS`) so an existing database needs no manual step.

Test footage note: a looping clip camera replays the same vehicles every loop, so the review queue and the alerts
fill with repeats of the same truck. Run clips with `EDGE_LOOP_FILES=off EDGE_FILES_ONCE=on` when checking the
wallboard: with `off` alone the edge treats the end of the file like a dropped stream and reopens it after 5 s
(`stream ended, reconnecting` in the log), so the clip still repeats.

---

## Cameras (ONVIF discovery and RTSP)

Onboarding any make, step by step: `docs_current/camera_onboarding.md`. Discovery takes the address as `host` or
`host:port` (ONVIF is on 80 for Hikvision/Dahua/Uniview, 8899 for XM/ESEE OEM cameras, 8000 Reolink, 2020 Tapo),
requires the device's ONVIF account, and asks the device for its media service path. A camera without ONVIF is
registered with `POST /api/cameras` and its RTSP URL.

ONVIF discovery returns one profile per stream. The API groups profiles by channel (Dahua `channel=N&subtype=S`, Hikvision `/Streaming/Channels/<N><SS>`), keeps only the highest-resolution stream as `rtsp_url`; the AI and the live view both read it. The sub-stream is dropped, and the API clears any `ai_rtsp_url` left by an earlier import when it starts. When resolution is not reported, the Hikvision `101` / `102` convention is used.

Discovered cameras are registered **switched off**: an NVR can offer 60 channels and one board analyses a few. In Settings > NVR, switch on the cameras to monitor with the **Monitor** switch (up to `MAX_ACTIVE_CAMERAS`, default 4) and give the gate cameras their Entry / Exit role. Switched-off cameras are not read at all (no decoding, no events, no live view); the edge picks up a change within 5 s. `PUT /api/cameras/{id}` with `{"status":"active"}` or `{"status":"inactive"}` does the same; over the limit it answers `409`. Running discovery again keeps the existing cameras and their choice; if the device's password was changed, their stream credentials are refreshed in place.

## Snapshot Storage

The archiver writes `/media/snapshots/<camera>_<session>.jpg` and stores the path in `event_sessions.thumbnail_key`. The API returns it as `snapshot_url`. `SNAPSHOT_RETENTION_DAYS` (default 7) and `SNAPSHOT_CLEANUP_INTERVAL_HOURS` (default 24) control cleanup. Deleting a camera never deletes its source video from `/videos`.

## Database

Fresh installs create four tables: `cameras`, `event_sessions`, `vehicle_sessions` and the indexes in `migrations/002_indexes.sql`, plus the gate wallboard columns in `003_snapshot_boxes.sql`, `004_review_columns.sql` and `005_track_links.sql` (track links on visits, `last_seen_at` on tracks). Init scripts run only on an empty volume; for a schema change run `docker compose down -v` (the 003/004/005 columns are the exception: the archiver adds them to an existing database at start-up).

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
│   ├── api                      # REST API server entry point
│   └── archiver                 # Session state machine + snapshot writer
├── cpp                          # C++ edge service
│   ├── apps                     # sentinel_edge (camera service)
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
│   └── monitoring               # Not deployed
├── internal
│   ├── api                      # HTTP handlers, router (cameras, ONVIF, events, MJPEG stream)
│   ├── archiver                 # Redis session state and database writes
│   ├── broker                   # RabbitMQ publisher and consumer
│   ├── config                   # Environment loader
│   ├── db                       # PostgreSQL pool and repositories
│   └── models                   # Shared data types
├── media                        # Snapshots (mounted at /media)
├── migrations                   # 001_initial.sql, 002_indexes.sql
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

- **No authentication:** the API has no auth. Add it before exposing the device outside a trusted network.
- **ONVIF:** discovery uses raw SOAP on the port typed with the address (`host:port`, default 80), asks the device for its media service path (`GetCapabilities`, fallback `/onvif/media`), and has been unit-tested against stubs, but not yet against a real Hikvision or Dahua NVR. Finding the port automatically (WS-Discovery) is not implemented; the hand-over sheet lists the common ports.
- **Browser stream limit:** about 6 parallel MJPEG streams per browser (HTTP/1.1 connection limit). Move to HTTP/2, WebRTC or WebSockets to lift it.
- **Observability:** Prometheus / Grafana configs exist but are not deployed.
- **No camera health:** `cameras.status` is written at creation and never updated; the edge reconnects a lost
  stream silently (`CameraReader.cpp`) and reports nothing. The wallboard header therefore shows the number of
  cameras monitored, not whether they are live, and the "camera offline" alert cannot fire. Planned as its own
  branch: a per-camera heartbeat from the edge (last frame time, published with the detections or on its own
  queue), stored by the archiver, shown in the header, the Alerts tab and a data-freshness indicator.
- **Operator name is a label, not a login:** the gate wallboard records review actions as "By operator (name)"
  with the name typed in Settings and kept in that browser. Anyone at the desk can type any name. Real
  identification waits for the authentication item above.
- **Live plate correction (planned as its own PR):** a misread that locks while the vehicle is still at the gate
  can only be fixed after the fact today (the Review tab sees tracks with no plate, not tracks with a wrong one),
  which is how the one-letter orphan exit below happens. Agreed design, from a review of how ALPR vendors and
  tolling back offices handle it: the OCR may only fill an empty plate; the operator may replace any plate but
  sends the version they saw (`WHERE plate_version = $n`), a stale version gets a 409 with the competing value
  and the screen shows OCR vs typed with Keep / Override; a late OCR read never overwrites an operator value;
  every replacement appends a `plate_corrections` row (who, when, old → new, reason, evidence frame) and re-keys
  the visit (void the wrong-plate visit, open the right one at the original time, never an invented exit). Not
  first-writer-wins: the OCR locks within frames and would beat the operator almost every time.
- **Visit class keeps the first sighting:** `vehicle_sessions.vehicle_type` is written when the row is inserted
  (entry, or an exit without entry) and never updated, so a vehicle classed `truck` at the entry and `bus` at the
  exit stays a truck. Candidate rule: keep the class of the track with the higher peak confidence.
- **File cameras when the file ends:** `EDGE_LOOP_FILES=off` alone reopens the file after 5 s (see the settings
  table); `EDGE_FILES_ONCE=on` is also needed to stop. Making `off` imply "once" would remove the surprise.
- **Gate wallboard follow-ups:** a Reports tab (daily/weekly counts, CSV) if the client asks for it; a date filter
  and paging on the Review tab once a real site shows how long the queue gets; exits whose plate differs from
  an open entry by one OCR look-alike are still recorded as "no entry on file" (seen once on a clip:
  HR55B4273 read with one letter dropped), a candidate for the plate-matching rules.

---

## Further Documentation

| Document | Content |
| :--- | :--- |
| `docs_current/camera_onboarding.md` | Bringing any camera or NVR onto the box: ONVIF and RTSP paths, vendor ports and URLs, camera settings, gate roles, per-site record |
| `cpp/docs/BUILDING.md` | Building on Windows, Linux and macOS |
| `cpp/docs/DESIGN.md` | Design rules, SOLID, code layout |
| `cpp/docs/CUTOVER.md` | Deployment checklist, ARM64 / RK3588 |
| `cpp/docs/MIGRATION_PHASES.md` | Migration history and measurements |
| `cpp/docs/MISRA_DEVIATIONS.md` | Static analysis profile and accepted deviations |
| `docs_cpp_migration/` | Change report (PDF), architecture and pipeline diagrams |
