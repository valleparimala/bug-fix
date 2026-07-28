# Sentinel AI Testing Strategy

## Test Pyramid

Sentinel AI uses layered testing:

- Unit testing for schemas, rule engines, alert matching, and utility logic.
- Smoke testing for service startup and critical health endpoints.
- Sanity testing for core end-to-end flows after each build.
- Regression testing for previously validated detection and alert scenarios.
- Integration testing for Redis, Kafka, PostgreSQL, MinIO, WebSocket, and Celery.
- Performance testing for ingestion, inference, queue depth, and alert latency.

## Unit Testing

Required unit test areas:

- Event schema validation.
- Camera config validation.
- Alert rule matching.
- Cooldown logic.
- Zone and polygon checks.
- Situation rules:
  - fight
  - crowd
  - fire/smoke
  - fall
  - loitering
  - vehicle intrusion
  - PPE violation
- Face matching threshold decision logic.
- RBAC permission checks.

## Smoke Testing

Smoke tests verify that the platform starts and minimal dependencies are reachable.

Smoke checklist:

- API `/health` returns success.
- Redis is reachable.
- Kafka topic `cctv.detections` is reachable.
- PostgreSQL migrations have run.
- MinIO bucket exists.
- Ingestion worker starts.
- Inference worker starts.
- Dashboard starts.

## Sanity Testing

Sanity tests verify that the main happy path still works:

- One sample stream pushes frames to Redis.
- Inference worker drains frames.
- Detection event is published.
- Event is persisted.
- API returns event.
- Dashboard receives event over WebSocket.
- Alert rule triggers notification.
- Clip metadata is created.

## Regression Testing

Regression tests use a curated set of sample clips and expected outcomes.

Regression scenarios:

- Fight clip produces fight event.
- Fire/smoke clip produces fire/smoke event.
- Fall clip produces fall event.
- Crowd clip produces crowd event.
- Loitering scenario produces loitering event after dwell threshold.
- Vehicle intrusion clip produces vehicle intrusion event.
- Employee without helmet in PPE zone produces PPE violation.
- Enrolled employee clip produces employee recognized.
- Unknown face in restricted zone produces unknown person.
- Low-confidence identity match requires review instead of auto-enforcement.

## Performance Testing

Performance tiers:

- 10 streams.
- 50 streams.
- 100 streams.
- 250 streams.
- 500 streams.
- 1,000 streams where feasible.

Measurements:

- Actual FPS per camera.
- Total processed FPS.
- Redis queue depth.
- Inference batch latency.
- End-to-end detection latency.
- Alert delivery latency.
- Kafka consumer lag.
- GPU utilization and VRAM.
- CPU, RAM, disk, and network usage.

## Security and Privacy Testing

Required checks:

- Unauthenticated API calls are rejected.
- Operator cannot access admin-only endpoints.
- Face recognition APIs require elevated roles.
- Audit log is written for employee enrollment and identity lookup.
- Secrets are not present in the repository.
- Expired JWT is rejected.
- Clip URL access follows configured authorization policy.
