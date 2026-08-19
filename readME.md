# Sentinel AI

## About the Project
Sentinel-AI is a real-time smart CCTV analytics and monitoring platform designed for security operations. The system ingests live RTSP camera feeds (or simulated streams), samples frames, applies deep-learning inference models (YOLO), aggregates and analyzes detections into temporal events, and broadcasts these events to an interactive control room dashboard.

### High-Level Data Flow
1. **Ingestion:** Go service captures RTSP streams or files via FFmpeg, downsamples frames, and publishes raw frame messages to RabbitMQ (`frames.full.*` and `frames.sampled.*`).
2. **Inference:** A Python worker consumes sampled frames, runs object detection models, parses situations (e.g., fight, fire, crowd), and publishes alerts to RabbitMQ (`events.detection`).
3. **Archiver:** Go service processes the pipeline via Redis-backed state machine tracking. Active occurrences (sessions) and frame-by-frame coordinate histories are committed to TimescaleDB. If flagged for archiving, a localized video clip is compiled via FFmpeg and saved in MinIO bucket storage.
4. **API Service:** A centralized Go broker exposes REST endpoints for configurations, cameras, events, and pre-signed video clips. Additionally, a WebSocket hub broadcasts incoming detection metadata.
5. **Dashboard:** A React single-page frontend displays grid views of live camera feeds, an interactive timeline of active events, and real-time incident notifications.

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

#### Python Environment Dependency Locks (Conda/Host)

- **ultralytics** == 8.4.77 (with ultralytics-thop == 2.0.20)
- **opencv-python** == 4.13.0.92
- **pika** == 1.4.1 (RabbitMQ Protocol Driver)

---

## Technical Stack & Version Matrix

| Dependency | Component / Version | Role / Notes |
| :--- | :--- | :--- |
| **Go** | `1.24` | Core backend microservices (`api`, `ingestion`, `archiver`, `alerting`) |
| **Python** | `3.10+` | Inference execution (`demo_yolo.py`) |
| **PostgreSQL** | `TimescaleDB (PG16)` | Event session ledger, metadata catalog, and time-series frames |
| **RabbitMQ** | `3.13-management` | High-throughput message broker and event distribution bus |
| **Redis** | `7-alpine` | Transient session state machine, debounce tracking, and expiry timers |
| **MinIO** | `Latest` | S3-compatible private object storage for frames and compiled MP4 event clips |
| **YOLO Models** | `YOLO11n` (installed by ultralytics) | Find rest of the model files in **Github Releases** |
| **React** | `18.3.1` | Dashboard UI with live-stream video grids, canvas overlays, and analytics |

---

## Setup & Execution Guide

Sentinel-AI operates on a **hybrid infrastructure model**:
* Go services, database, storage, and queue managers run inside Docker containers.
* The Python YOLO Inference Engine runs directly on the host machine (with CUDA GPU access) to minimize virtualization, networking overhead, and library issues during deep-learning operations.

### Prerequisites
* Docker and Docker Compose
* Python 3.10+ (CUDA configured if utilizing GPU)

---

### Step 1: Clone and Configure Environment Variables
```bash
git clone -b demo https://github.com/Hanyaa-Technologies/SENTINEL-AI---CCTV-INTELLIGENCE.git
cd SENTINEL-AI---CCTV-INTELLIGENCE
```


Copy the example environment configuration to establish fallback credentials across Go, Python, and SQL services.

```bash
cp .env.example .env
```

---

### Step 2: Set Up and Run Python Inference Engine
```bash
cd internal/inference
```

Download and place model files from **Github Releases** here. Base model  file will be downloaded by paddle paddle package.

Create a virtual environment on the host machine and install the dependencies needed for camera tracking and deep learning.

```bash
# Create and activate python or conda virtual environment
python -m venv venv
source venv/bin/activate  # On Windows: venv\Scripts\activate

# Install required deep learning and system packages
pip install -r requirements.txt
```
### 2. Install Manual GPU Binaries (CUDA 12)
pip install torch torchvision torchaudio --index-url https://download.pytorch.org/whl/cu121
python -m pip install paddlepaddle-gpu==2.6.0.post120 -f https://www.paddlepaddle.org.cn/whl/linux/mkl/avx/stable.html
pip install nvidia-cudnn-cu12 nvidia-cublas-cu12

## ▶️ How to Run the Inference Script

Before running your Python script on Linux, you **must** map the NVIDIA libraries so the system can find them. 

Run these two lines in your terminal before executing your code:

```bash
# 1. Map the CUDA/cuDNN libraries
export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:$VIRTUAL_ENV/lib/python3.12/site-packages/nvidia/cudnn/lib:$VIRTUAL_ENV/lib/python3.12/site-packages/nvidia/cublas/lib

Run the Python worker directly inside a terminal window:
```bash
python demo_paddle.py
```
*Note: This worker will bind to the RabbitMQ exchanges configured in the local infrastructure to consume downsampled JPEGs, execute model inference, and output events.*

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
| **5173** | React - Nginx Webpage | `http://localhost:5173` | Interactive Frontend Control Room |
| **8000** | Go API Server | `http://localhost:8000` | REST API, WebSocket (`/ws/events`) |
| **15672** | RabbitMQ Management | `http://localhost:15672` | Broker statistics, queue monitoring, and exchanges (User: `sentinel`) |
| **9000** | MinIO Object Store API | `http://localhost:9000` | S3 API endpoint for asset upload and pre-signed streaming links |
| **9001** | MinIO Web Console | `http://localhost:9001` | Object storage storage manager |
| **5432** | TimescaleDB (PostgreSQL)| `localhost:5432` | Primary transactional relational database |
| **6379** | Redis Server | `localhost:6379` | Cache, event debounce, and expiry listeners |

---

## Service Credentials

| Port | Service | Credentials |
| :--- | :--- | :--- |
| **15672** | RabbitMQ Management | sentinel : sentinel_dev_password |
| **9001** | MinIO Web Console | sentinel : sentinel_dev_password |
| **5432** | TimescaleDB (PostgreSQL)| sentinel : sentinel_dev_password |

---

## AI Detection Classes & System Taxonomy

The system leverages multiple specialized models to classify incoming bounding boxes. Detection categories are declared in `demo_yolo.py` and normalized inside `data.jsx` to be translated for UI:

*   **Person (`person`):** Standard telemetry detection (YOLO class `person`).
*   **Vehicle (`vehicle`):** Grouped vehicle classes (`car`, `truck`, `bus`, `motorcycle`, `bicycle`).
*   **Animal (`animal`):** Grouped wildlife classes (`bird`, `cat`, `dog`, `horse`, `sheep`, `cow`, `elephant`, `bear`, `zebra`, `giraffe`).
*   **Crowd Detected (`crowd`):** Automated spatial grouping triggered when the headcount in a specific camera zone exceeds `NUM_PEOPLE_CROWD`.
*   **Fire / Smoke (`fire` / `smoke`):** Specialized fire and smoke safety classifications.
*   **Violence Detected (`fight`):** Anomaly alerts mapped directly from physical violence detection models.
*   **PPE Violation (`ppe-violation`):** Safety gear violations (`NO-Safety Vest`, `NO-Mask`, `NO-Hardhat`).

---

## Adding a New Detection Category (Developer Guide)

To introduce a new object or incident category (e.g., `intrusion`) into the Sentinel-AI pipeline, you must update the configuration mapping in three core areas: the Python Inference Engine, the Go Archiver Service, and the React Dashboard Taxonomy.

Follow this step-by-step checklist to ensure correct integration:

#### Step 1: Update the Python Inference Engine (`internal/inference/demo_yolo.py`)

The Python worker must map raw YOLO class strings to normalized system categories and register them as valid alerts.

1. **Register the Category Mapping:**
   Locate the `get_category(class_name)` function. Map your model's raw class outputs to a normalized system-wide category key (e.g., `intrusion`):
   ```python
   def get_category(class_name):
       categories = {
           # Existing mappings...
           'yolo-res-class-name': 'our-event-name'
           # Example:
           'intrusion-zone': 'intrusion',  # Maps raw YOLO output to standard system key
           'unauthorized-area': 'intrusion',
           'intrusion': 'intrusion'
       }
       return categories.get(class_name, None)
   ```

2. **Enable Alert Triggering:**
   Locate the `ALERT_TRIGGERS` list inside `callback()`. Add your normalized category key to this array to allow the frames to be published to RabbitMQ and validated as true occurrences:
   ```python
   ALERT_TRIGGERS = [
       "fire", "smoke", "fight", "ppe-violation", "crowd", "animal", "vehicle",
       "intrusion" # Enables DB writes and S3 video archiving for this category
   ]
   ```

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
│   ├── alerting                 # NOT IMPLEMENTED !
│   ├── api                      # REST API & WebSocket server entry point
│   ├── archiver                 # State tracking and FFmpeg clip compiler service
│   ├── inference                # PYTHON IMPLEMENTATION !
│   └── ingestion                # RTSP/File stream capture worker service
├── frontend
│   └── dashboard                # React Single Page App UI code
├── .env.example                 # Sample env file for environment variables
├── go.mod
├── go.sum
├── infra
│   ├── docker                   # Docker deployment configurations
│   └── monitoring               # NOT IMPLEMENTED !
├── internal
│   ├── alerting                 # NOT IMPLEMENTED !
│   ├── api                      # HTTP Handlers, middleware, WebSockets, router
│   ├── archiver                 # Redis state managers and DB hooks
│   ├── broker                   # RabbitMQ publisher and consumer wrappers
│   ├── config                   # Unified environment loader
│   ├── db                       # TimescaleDB pool connection & repositories
│   ├── inference                # YOLO models and Python worker
│   ├── ingestion                # Frame samplers and RTSP processing
│   ├── models                   # Global relational mapping definitions
│   └── storage                  # S3 storage controllers (MinIO client wrapper)
└── migrations                   # Database schema, hypertables, and retention scripts
```

---

## Current Status, Ideas & Outstanding Work (To-Do List)

The current iteration of the repository is optimized for developer verification and local environments. Some features are **partially implemented**, bypassed for ease of setup, or earmarked for architectural **improvements**:

### Security & Operational Work

- **JWT Security Bypass**: Token validation middleware in internal/api/router.go is currently **disabled** to facilitate direct local development and testing. Authentication must be re-enabled **prior** to production staging.

- **Alerting Service Verification**: The alerting worker (cmd/alerting) is scaffolding-complete but has not been connected to a production SMTP configuration. Triggered alerts remain inside local logs.

- **Observability Stack**: Prometheus and Grafana container configurations are mapped out but have **not** yet been deployed in active monitoring profiles.

- **TimescaleDB Hypertables Scaling**: SQL files configure structured time-series tables (detection_frames), but execution scales have only been validated with short, local video file loops. High-load volume benchmarks are **pending**.

### Configuration & Settings Tab Improvements

- **Dynamic Config Propagation**: Develop a mechanism to propagate settings changes from the settings tab directly to update active Go configuration environment variables in real-time.

- **UI Defaults Restoration**: Add a "Reset to Default Values" button to the AI settings UI panel within the Settings tab.

- **Spotlight Aspect Ratio Correction**: Improve UX consistency by resolving camera tile aspect ratio distortion inside the spotlight detailed view.

### Streaming & Protocols Optimization

- **Standardized ONVIF Client**: The ONVIF discovery helper currently uses raw, manual SOAP XML commands to parse endpoints. This should be refactored to utilize a standard Go ONVIF client package for cleaner error handling and compliance.

- **Dual-Stream CCTV Pipeline**: Optimize processing performance by utilizing camera sub-streams for the dashboard layout grid rendering, while isolating the high-resolution main streams for inference engine frame-sampling.

- **Overcoming Browser Stream Bottlenecks**: The UI is currently limited to **6 parallel camera streams** due to browser HTTP/1.1 connection pooling restrictions. Resolve this boundary by migrating streaming paths to HTTP/2 (HTTPS), WebRTC, or persistent WebSockets.

### Inference & State Coordination Upgrades

- **Local Disk Caching for Video Clips**: The pipeline writes individual JPEGs to local host directories (/tmp/sessions/*) before assembling them into event MP4 clips via FFmpeg. Evaluate the performance and disk-wear of this disk caching, and explore stream-segment cutting or memory-buffered arrays as alternatives.

- **Advanced Crowd Clustering**: Enhance the basic crowd detection logic—which currently aggregates a simple headcount and calculates a broad enclosing bounding box.

- **Session Association via IoU**: Improve the state machine's temporal tracking. In addition to the Redis key-expiry TTL mechanism, implement Intersection over Union (IoU) overlapping of bounding boxes to coordinate frame-to-frame session integrity.