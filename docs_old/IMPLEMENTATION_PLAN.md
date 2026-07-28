# Sentinel AI Implementation Plan

## Delivery Summary

Build Sentinel AI over five 2-week sprints plus a short Sprint 0 readiness phase. The plan delivers a production-oriented system for 1,000 CCTV feeds and includes the expanded requirements for employee helmet detection and governed employee face recognition.

Team:

- Backend/Platform Engineer
- AI/Inference Engineer
- Frontend Engineer
- DevOps/QA-Security Engineer

Definition of Done for every sprint:

- Code or configuration exists in the repository.
- New behavior has tests, validation scripts, or documented acceptance checks.
- Services expose logs and metrics.
- Documentation is updated.
- Sprint demo proves working behavior.

## Sprint 0: Planning and Setup Readiness

Goal: create the delivery foundation.

Key outcomes:

- Git repository and branch model.
- Sprint board.
- Base monorepo structure.
- Environment template.
- Hardware readiness checklist.
- Sample RTSP or video test assets.

Acceptance:

- Repo structure is ready.
- Team can run the local infrastructure stack.
- Sample video/RTSP sources are identified.

## Sprint 1: Foundation and Single-Camera Pipeline

Goal: prove one source through ingestion, queue, event publication, storage, and API.

Stories:

- Create Docker Compose baseline for Redis, Kafka, PostgreSQL/TimescaleDB, MinIO, API, and workers.
- Create database baseline for cameras, events, stream health, alert rules, alert logs, clips, employees, face embeddings, and audit logs.
- Implement single-camera ingestion with 5 FPS sampling, 640x640 resize, JPEG quality 80, and Redis queue cap.
- Implement mock inference worker and Kafka `cctv.detections` publishing.
- Implement FastAPI baseline with health, cameras, events, and metrics endpoints.

Acceptance:

- One RTSP/sample source generates persisted events.
- API returns camera and event records.
- Redis queue is bounded.
- Kafka events use the agreed schema.

## Sprint 2: GPU Inference, Situation Rules, Helmet and Face Foundations

Goal: move from mock events to real AI detections and initial classification.

Stories:

- Validate CUDA and RTX 5090 access from the inference container.
- Load YOLO model and export or configure TensorRT FP16 engine.
- Implement batched inference with default batch size 32.
- Implement rules for fight, crowd, fire/smoke, fall, loitering, vehicle intrusion, and PPE violation.
- Add helmet detection model path and class mapping.
- Add face detection and embedding pipeline interface.
- Add employee enrollment data model and embedding storage contract.
- Add metrics for FPS, latency, batch size, queue depth, GPU usage, and VRAM.

Acceptance:

- Real detections appear in Kafka events.
- At least three situation classes can be demonstrated.
- PPE violation can be triggered using configured test input or synthetic detections.
- Face recognition pipeline contract is ready even if final model tuning continues.

## Sprint 3: Scale Ingestion, APIs, Auth, and Identity Management

Goal: scale workers and expose production APIs.

Stories:

- Implement worker partitioning for 20 workers and 50 cameras per worker.
- Add reconnect logic and stream health state.
- Implement camera, event, clip, alert rule, employee, and face enrollment APIs.
- Add JWT authentication and RBAC.
- Add WebSocket authentication.
- Build multi-stream load test harness.

Acceptance:

- Multiple workers process streams without duplicate ownership.
- APIs are authenticated and role-protected.
- Employee enrollment and face profile management APIs exist.
- Multi-stream load test produces a repeatable report.

## Sprint 4: Alerts, Clip Archive, Dashboard, PPE, and Face Recognition Workflows

Goal: deliver the operator incident workflow.

Stories:

- Implement alert rules, cooldowns, alert logs, and notification dispatch.
- Add email and webhook adapters first.
- Implement event-triggered clip archive to MinIO/S3.
- Build dashboard login, camera grid, alert feed, event details, acknowledge action, and clip access.
- Add dashboard treatment for PPE violations.
- Add dashboard treatment for employee recognized, unknown person, and restricted person events.
- Add audit logs for identity actions and alert acknowledgement.

Acceptance:

- A detected incident appears in the dashboard.
- Matching alert rules dispatch notifications.
- Clip metadata and object storage links are available.
- PPE and identity events are visible and auditable.

## Sprint 5: Production Hardening and 1,000-Camera Readiness

Goal: prepare for production rollout.

Stories:

- Tune batch size, FPS, Redis limits, JPEG quality, thresholds, and worker count.
- Run staged load tests: 100, 250, 500, and 1,000 streams where feasible.
- Build Grafana dashboards and Prometheus alert rules.
- Harden JWT, secrets, container configuration, audit logs, and identity data access.
- Create deployment, restart, troubleshooting, backup, and operator runbooks.

Acceptance:

- Final load-test report exists.
- Monitoring and alerting are operational.
- Security and privacy checklist is complete.
- Deployment and handoff documentation is ready.

## Key Risks

- Real 1,000-camera access may not be available during development.
- TensorRT export can require model-specific tuning.
- Helmet detection may require custom PPE data for accuracy.
- Face recognition requires consent, governance, audit, and strong threshold tuning.
- Loitering requires tracking stability across frames.
- Clip archiving requires rolling pre-event buffers for production-quality evidence.

## Stored Detailed Sprint Sheet

The detailed story/task spreadsheet is stored at:

```text
docs/SENTINEL_AI_Detailed_Sprint_Plan.xlsx
```
