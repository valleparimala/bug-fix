# 2.2 PostgreSQL Database

Sentinel-AI uses plain PostgreSQL 16 (`postgres:16-alpine`). TimescaleDB is not used: the only hypertable (`detection_frames`) was removed because nothing read it. The container is tuned for an edge board: `shared_buffers=128MB`, `max_connections=30`, `effective_cache_size=256MB` (about 35 MiB resident when idle). The Go services open at most `DB_MAX_CONNS` (default 10) connections each.

## 1. Tables

```
 [cameras] ──◄ [event_sessions]
     │
     └──◄ [vehicle_sessions]   (entry/exit camera, ON DELETE SET NULL)
```

The schema is created by `migrations/001_initial.sql` (tables) and `migrations/002_indexes.sql` (indexes and `fuzzystrmatch`). Both run only when the Postgres volume is empty. To change the schema during development run `docker compose down -v` first.

### `cameras`
| Column | Notes |
| :--- | :--- |
| `id` | UUID primary key |
| `name`, `location` | Display values |
| `rtsp_url` | Stream the dashboard shows (main stream, or a `/videos/...` file) |
| `ai_rtsp_url` | Deprecated, always empty: the API clears it at start-up. The AI reads the main stream `rtsp_url` |
| `status` | `active`, `inactive` or `error` |
| `fps_target`, `gate_role` | Frame rate target; `general`, entry or exit role for plate logging |
| `deleted_at` | Soft delete. A deleted camera is hidden but its history stays |

### `event_sessions`
One row per tracked occurrence (a vehicle or object seen over time).
`session_id`, `camera_id`, `class_name`, `severity` (`low`/`warning`/`critical`), `status` (`active`/`cooling_down`/`closed`), `started_at`, `last_seen_at` (005; last sighting while open, written by the archiver every few seconds), `ended_at`, `duration_seconds`, `peak_confidence`, `frame_count`, `metadata` (JSONB: plate, situations), `created_at`.
`thumbnail_key` holds the local path of the cover JPEG (`/media/snapshots/<camera>_<session>.jpg`). The API returns it as `snapshot_url`. The file is deleted after `SNAPSHOT_RETENTION_DAYS`; the row stays.

### `vehicle_sessions`
Gate access and plate log: `plate_number`, `vehicle_type`, `authorization_status`, `entry_camera_id` / `exit_camera_id`, `entry_time` / `exit_time`, `session_status` (`OPEN`/closed), `entry_image` / `exit_image` (snapshot paths). `entry_session_id` / `exit_session_id` (005) point at the track (`event_sessions.session_id`) that recorded each side; the API derives from it how long the vehicle stood at the camera (so far while the track is open, final once it closed).

## 2. Indexes (`002_indexes.sql`)
* `event_sessions (camera_id, started_at DESC)` for the event list
* `event_sessions (class_name, status) WHERE status = 'active'`
* `vehicle_sessions (plate_number, session_status, entry_time)` for plate matching (with `fuzzystrmatch` for near-matches)

## 3. Removed
`detection_frames`, `stream_health`, `zones`, `alert_rules`, `alert_log`, `users`, `audit_log`, `system_settings` and the `clip_key` / `frame_key` columns were removed. None was read by the API or dashboard.
