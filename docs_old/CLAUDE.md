# CLAUDE.md — Sentinel AI Developer Continuation Guide

This is the handoff document for continuing Sentinel AI development.
Read before making changes. Check [README.md](README.md) for quick-start and API reference.

---

## Current Project State

The full simulation pipeline is wired and working:

- **Ingestion** generates synthetic frames for N virtual cameras via `SimSource`
- **Inference** runs `SimDetector` which produces zone-specific detections (PPE, fight, fire, crowd, fall, vehicle)
- **Classifier** interprets raw detections into `SituationLabel` events (rule-based, no ML needed)
- **API** serves REST + WebSocket on port 8000
- **Alerting** matches events to alert rules and dispatches via SMTP/webhook
- **Archiver** saves frames/clips to MinIO and events to TimescaleDB
- **Dashboard** shows mock data (runs without API) + connects to live WebSocket when available

To run everything: `cp .env.example .env && cd infra/docker && docker compose up --build`

---

## Key Files

### Simulation layer
| File | Role |
|---|---|
| `internal/ingestion/sim.go` | `SimSource` — 1 goroutine per camera, publishes `FrameMessage` at 1 FPS |
| `internal/inference/sim_detector.go` | `SimDetector` — realistic detections seeded by camera zone + time bucket |
| `.env.example` | Defaults with `SIMULATION_MODE=true` |

### Core pipeline
| File | Role |
|---|---|
| `internal/models/models.go` | All shared types: `FrameMessage`, `DetectionEvent`, `Detection`, `SituationLabel`, DB entities |
| `internal/inference/worker.go` | Reads frames queue, runs Detector + Classifier, publishes `DetectionEvent` |
| `internal/inference/classifier.go` | Rule-based classifier: fight, fire, fall, crowd, PPE, vehicle |
| `internal/broker/rabbitmq/` | AMQP wrappers: connection, publisher, consumer |
| `internal/config/config.go` | Env-driven `Config` struct with `getEnv/getInt/getBool/getFloat` helpers |

### Frontend
| File | Role |
|---|---|
| `frontend/dashboard/data.jsx` | Mock data: 16 cameras, 14-day incident log, seeded PRNG (mulberry32) |
| `frontend/dashboard/image-slot.js` | `<image-slot>` web component — RTSP URL / video folder / file input |
| `frontend/dashboard/tab-live.jsx` | Camera grid — `cfg`/`showSlot` pattern for z-index-safe slot toggle |
| `frontend/dashboard/app.jsx` | App shell — `useLiveSocket` hook, `LiveBadge` (LIVE vs SIM indicator) |

---

## How to Add a New Detection Type

**Step 1 — Model** (`internal/models/models.go`):
```go
SituationMyType SituationLabel = "my_type"
```

**Step 2 — Classifier** (`internal/inference/classifier.go`):
```go
// Add to Rules struct:
MyTypeConf float64

// Add to DefaultRules():
MyTypeConf: 0.65,

// Add to Classify():
myItems := filterByClass(dets, "my_class")
for _, d := range myItems {
    if d.Confidence >= c.rules.MyTypeConf {
        labels = append(labels, models.SituationMyType)
        break
    }
}
```

**Step 3 — SimDetector** (`internal/inference/sim_detector.go`):
Add a factory function that returns detections your classifier rule will trigger on, then wire it into a camera zone case in `Detect()`.

**Step 4 — Frontend** (`frontend/dashboard/data.jsx`):
- Add entry to `INCIDENT_TYPES` array: `{key:'my_type', label:'My Type', icon:'…'}`
- Add detections to `DET_LIBRARY` for relevant cameras

**Step 5 — Badge colors** (`frontend/dashboard/ui.jsx`):
- Add color entry to the `TypeBadge` color map

---

## How to Replace SimDetector with a Real Model

The `Detector` interface in `internal/inference/worker.go`:
```go
type Detector interface {
    Detect(cameraID string, jpegData []byte) ([]models.Detection, error)
}
```

Steps:
1. Create `internal/inference/yolo_detector.go`:
   ```go
   type YOLODetector struct { /* CGo/ONNX/TensorRT state */ }
   
   func NewYOLODetector(modelPath, device string) *YOLODetector { … }
   
   func (y *YOLODetector) Detect(cameraID string, jpeg []byte) ([]models.Detection, error) {
       // decode jpeg → tensor → engine.Run() → parse output → []Detection
   }
   ```

2. In `cmd/inference/main.go`, change the `else` branch:
   ```go
   detector = inference.NewYOLODetector(cfg.ModelPath, cfg.InferenceDevice)
   ```

3. Class names your model returns must match what `classifier.go` expects:
   `"person"`, `"helmet"`, `"fire"`, `"smoke"`, `"car"`, `"truck"`, `"bus"`, `"motorbike"`

4. Update the inference `Dockerfile` to use `nvidia/cuda` base with TensorRT.

5. Uncomment the GPU `deploy.resources` block in `infra/docker/docker-compose.yml`.

---

## How to Add a New API Endpoint

All handlers live in `internal/api/handlers/`. Pattern:

1. Create `internal/api/handlers/my_resource.go`
2. Register route in `cmd/api/main.go` (or wherever the router is initialized)
3. Use `internal/store/` for DB queries
4. Attach the JWT middleware to protected routes

---

## How to Extend the WebSocket Event Stream

The API consumes `api.events` queue and pushes `DetectionEvent` JSON to connected clients.  
The dashboard connects at `ws://localhost:8000/ws/events` and shows a **LIVE** badge.

To push additional event shapes:
1. Modify the API WebSocket handler to wrap/annotate events before sending
2. Update the `useLiveSocket` hook in `frontend/dashboard/app.jsx` to handle new fields
3. Access live events in tabs via `window.SENTINEL_LIVE.liveEvents`

---

## Environment Variables Quick Reference

| Variable | Default | Notes |
|---|---|---|
| `SIMULATION_MODE` | `false` | `true` = SimSource + SimDetector, no cameras/GPU needed |
| `SIM_CAMERA_COUNT` | `16` | Virtual cameras (each gets a zone profile) |
| `SIM_EVENT_RATE` | `0.15` | Fraction of frames producing detections (~1 in 7) |
| `SIM_FPS` | `1` | Frames per second per simulated camera |
| `CAMERA_RTSP_URLS` | — | Real cameras: `camID=rtsp://host/path,...` |
| `MODEL_PATH` | `/models/yolo11.engine` | TensorRT engine path |
| `JWT_SECRET` | `change-me` | **Must change in production** |
| `RABBITMQ_URL` | local guest | `amqp://sentinel:pass@rabbitmq:5672/` in compose |
| `DATABASE_URL` | local sentinel | TimescaleDB connection string |

---

## RabbitMQ Topology

Exchange: `sentinel` (topic type, durable)

```
[ Ingestion Service ]
  │
  ├──► publishes "frames.full.<camera_id>" ─────► [ stream-cameraID-xxxx ] (Queue) ──► Live Tab MJPEG Stream
  │
  └──► publishes "frames.sampled.<camera_id>" ──► [ inference.frames ] (Queue) ──► Python YOLO (Consumes)
                                                                                         │
                                                                                 publishes "events.detection"
                                                                                         │
   ┌───────────────────────────────────┬─────────────────────────────────────────────────┘
   ▼                                   ▼                                                 ▼
[ api.events ] (Queue)        [ alerting.events ] (Queue)                       [ archiver.events ] (Queue)
   │                                   │                                                 │
Go API WebSocket                    Go Alerting                                       Go Archiver
   │                                   │                                                 │
React Bounding Boxes            Emails & Webhooks                                 Postgres & MinIO
```

Management UI: http://localhost:15672 (sentinel / sentinel_dev_password)

---

## Database Schema

**Engine:** TimescaleDB on PostgreSQL 16.  
Migrations in `migrations/` run automatically via `docker-entrypoint-initdb.d`.

Hypertables (time-series):
- `events(occurred_at)` — 90-day retention
- `stream_health(recorded_at)` — 30-day retention

Key tables: `cameras`, `zones`, `events`, `alert_rules`, `alert_logs`, `clips`, `users`

---

## Frontend Architecture Notes

The dashboard is intentionally bundler-free (CDN React 18.3.1 + Babel standalone):
- No `npm install` — open `index.html` directly or serve with nginx / Python http.server
- JSX loads in dependency order defined in `index.html`: `data.jsx → ui.jsx → tab-*.jsx → app.jsx`
- `<image-slot>` uses shadow DOM — fully compatible with React since React just renders a plain HTML element
- Mock data in `data.jsx` is always active; it uses a seeded PRNG (mulberry32) so output is deterministic
- Live data from WebSocket is merged into `window.SENTINEL_LIVE` by the `useLiveSocket` hook in `app.jsx`

**Critical pattern in `tab-live.jsx`** — z-index isolation for `<image-slot>`:
```jsx
const [cfg, setCfg] = useState(false);         // configuring mode
const showSlot = hasSource || cfg;             // slot visible when active or configuring
// image-slot always mounted (preserves internal state):
<image-slot style={{ visibility: showSlot ? 'visible' : 'hidden',
                     pointerEvents: showSlot ? 'auto' : 'none' }}/>
// backdrop only renders when slot is hidden (prevents z-index blocking):
{!showSlot && <img src={feedScene(cam)}/>}
```

---

## Known Limitations / Next Steps

### Blocking for production
- [ ] Real YOLO/TensorRT detector — `StubDetector` / `SimDetector` produces no real inferences
- [ ] WebSocket auth — currently unauthenticated; add JWT validation on upgrade
- [ ] Camera registry from DB — currently `CAMERA_RTSP_URLS` env var; switch to DB-driven dynamic loading
- [ ] Loitering detection — needs per-track dwell timer (temporal state); currently excluded from Classifier

### Architecture improvements
- [ ] Grafana dashboards — Prometheus scrape targets configured; no dashboards provisioned yet
- [ ] Clip generation in Archiver — stubs exist; wire ffmpeg to extract clips from stored frames
- [ ] Kubernetes manifests — current deploy is docker compose only
- [ ] Multi-GPU inference — add horizontal scaling with one inference replica per GPU
- [ ] Face recognition workflow — `SituationEmployeeRecognized` / `SituationRestrictedPerson` defined in models but not classified

### Frontend improvements
- [ ] WebSocket reconnect with exponential backoff (current: fixed 5s retry)
- [ ] Real event feed merging into Dashboard + Sentinel-ON tabs (currently WebSocket events only update the notification list)
- [ ] Camera registry page (CRUD for cameras in DB)
