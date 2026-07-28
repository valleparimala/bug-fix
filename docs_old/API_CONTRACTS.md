# Sentinel AI API and Event Contracts

## REST APIs

| Method | Path | Auth | Purpose |
|---|---|---|---|
| GET | `/health` | None/internal | Service health. |
| GET | `/api/cameras` | Public | List cameras and health. |
| GET | `/api/cameras/{id}` | JWT | Get camera detail. |
| GET | `/api/cameras/{id}/stream` | Public | Live MJPEG or proxied stream with overlay. |
| POST | `/api/cameras/upload` | Public | Form file uploads and creates camera records |
| DELETE | `/api/cameras/{id}` | Public | Deletes a camera from all records and the media file |
| GET | `/api/events` | JWT | Query events by camera, situation, time, confidence. |
| GET | `/api/events/{id}` | JWT | Get event detail. |
| GET | `/api/events/{id}/clip` | JWT | Get clip metadata or pre-signed URL. |
| GET | `/api/events/stats/total_count` | Public | Get the db count of events |
| GET | `/api/alerts/rules` | Admin JWT | List alert rules. |
| POST | `/api/alerts/rules` | Admin JWT | Create alert rule. |
| PUT | `/api/alerts/rules/{id}` | Admin JWT | Update alert rule. |
| POST | `/api/alerts/{id}/ack` | JWT | Acknowledge alert. |
| GET | `/api/employees` | Admin JWT | List enrolled employees. |
| POST | `/api/employees` | Admin JWT | Create employee identity profile. |
| POST | `/api/employees/{id}/face-enrollments` | Admin JWT | Add consented face enrollment. |
| DELETE | `/api/employees/{id}/face-enrollments/{enrollment_id}` | Admin JWT | Remove face enrollment. |
| GET | `/api/metrics` | Internal | Prometheus metrics. |


## WebSocket

| Path | Auth | Purpose |
|---|---|---|
| `/ws/live` | ~~JWT~~ | ~~Broadcast live detection events to dashboard clients.~~|
| `/ws/events` | Public | Bypass chi logging and DetectionEvent payloads to frontend|

## Kafka Topic

Topic:

```text
cctv.detections
```

Event shape:

```json
{
  "event_id": "uuid-v4",
  "camera_id": "cam_042",
  "timestamp": 1717200000.123,
  "fps_actual": 4.9,
  "detections": [
    {
      "class_name": "person",
      "confidence": 0.91,
      "bbox": [10, 20, 200, 300],
      "track_id": 17
    }
  ],
  "situations": ["ppe_violation"],
  "identity": {
    "employee_id": "emp_1007",
    "match_confidence": 0.92,
    "decision": "employee_recognized"
  },
  "frame_path": "s3://sentinel-clips/cam_042/1717200000.jpg",
  "clip_path": "s3://sentinel-clips/cam_042/1717200000.mp4"
}
```

## Situation Labels

- `fight`
- `fire_smoke`
- `fall`
- `crowd`
- `loitering`
- `vehicle_intrusion`
- `ppe_violation`
- `employee_recognized`
- `unknown_person`
- `restricted_person`
- `face_match_low_confidence`
