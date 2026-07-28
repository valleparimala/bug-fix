# Sentinel AI Requirements

## Business Goal

Build a real-time CCTV intelligence system that helps security teams detect, verify, respond to, and audit incidents across a large camera estate.

## Baseline Scale Targets

- 1,000 RTSP cameras.
- 5 FPS sampling per camera.
- 5,000 FPS aggregate processing target.
- Less than 500 ms detection pipeline latency target.
- Less than 5 seconds alert delivery target.
- 99.9 percent uptime target.
- 30-day rolling event clip retention.

## Detection Requirements

The system must detect and classify these situations:

| Situation | Requirement Description | Initial Logic |
|---|---|---|
| Fight | Detect possible physical altercation between people. | Two or more persons in close proximity with overlap or motion cues. |
| Fire and smoke | Detect visible fire or smoke events. | Fire/smoke class detected above threshold. |
| Person fall | Detect a person changing to a horizontal/fallen posture. | Person bounding box aspect ratio and temporal transition. |
| Crowd | Detect crowd density above configured zone thresholds. | Person count per frame or zone. |
| Loitering | Detect person dwell time beyond allowed threshold. | Track ID remains inside configured zone. |
| Vehicle intrusion | Detect vehicle entering restricted polygon zone. | Vehicle bbox intersects restricted polygon. |
| Helmet/PPE violation | Detect employee/person without required helmet in configured work zones. | Person detected in PPE zone without associated helmet class. |
| Face recognition | Identify enrolled employees or flag unknown persons in governed zones. | Face detection plus embedding match against authorized employee gallery. |

## Helmet Detection Requirement

Helmet detection is required for employee safety compliance in areas such as factories, warehouses, construction zones, loading docks, and maintenance areas.

Functional requirements:

- Detect `person`, `helmet`, and `no_helmet` or infer missing helmet from person-to-helmet association.
- Configure PPE-required zones per camera.
- Generate `ppe_violation` events when a person in a PPE zone is not wearing a helmet.
- Include camera ID, timestamp, zone ID, bbox, confidence, and evidence frame/clip.
- Support per-zone thresholds and cooldowns to reduce duplicate alerts.
- Display PPE violations on the dashboard with severity and clip link.

## Face Recognition Requirement

Face recognition is required only for authorized employee identity workflows, such as access-zone validation, employee presence verification, and unknown-person alerts in restricted staff-only areas.

Functional requirements:

- Support employee enrollment with consent record, employee ID, name, role, department, and face embedding.
- Store face embeddings securely, not raw enrollment images unless explicitly required.
- Match detected faces against enrolled employee embeddings.
- Emit identity-related events:
  - `employee_recognized`
  - `unknown_person`
  - `restricted_person`
  - `face_match_low_confidence`
- Require configurable confidence thresholds and human review for enforcement decisions.
- Log all enrollment, match, search, and access actions for audit.
- Support retention rules for embeddings, event images, and clips.

Governance requirements:

- Use only with consent and customer-approved policy.
- Restrict access to identity results using RBAC.
- Avoid using face recognition as the sole basis for disciplinary or legal action.
- Provide opt-out/removal workflow where legally required.

## Platform Requirements

- Ingestion workers must reconnect dropped streams with capped exponential backoff.
- Redis frame queue must be bounded to prevent unbounded memory growth.
- Kafka must fan out detection events to alerts, dashboard, and archiver.
- PostgreSQL must store event, camera, health, alert, clip, employee, and audit metadata.
- MinIO/S3 must store event clips, thumbnails, and optional evidence images.
- APIs must use JWT authentication.
- Admin APIs must be role-protected.
- Prometheus metrics and Grafana dashboards must cover pipeline health.

## Non-Functional Requirements

- Scalable service boundaries.
- Fault-isolated ingestion, inference, alerting, dashboard, and archive services.
- Observable queue depth, FPS, latency, GPU usage, alert delivery, and storage health.
- Secure handling of camera credentials, alert credentials, JWT secrets, and employee biometric data.
- Runbook-driven deployment and support.
