# 2.6 Archiver Service (Go)

`cmd/archiver` consumes `events.detection` from RabbitMQ (queue `archiver.events`), tracks each vehicle/object as a session in Redis, and writes the results to PostgreSQL and local disk. It does not compile video clips and does not use object storage.

## Flow
1. **Event in:** the C++ edge publishes detections with a tracker id (`unique_identifier`), a confidence, an optional plate, and a JPEG crop/frame.
2. **Session start:** `SETNX session:<camera>:<id>` with a 15 s sliding TTL. If the key is new, a `SessionState` (session id, start time, frame count, peak confidence, snapshot path, has-plate flag) is stored in `session_meta:<camera>:<id>` (1 h TTL) and a row is inserted into `event_sessions` after `minFrames` valid frames.
3. **Snapshot:** a JPEG is saved to `/media/snapshots/<camera>_<session>.jpg` when the session starts, when a plate first appears, or when confidence beats the previous peak. The path is stored in `event_sessions.thumbnail_key`.
4. **Plates:** `ProcessLicensePlate` normalises the plate, applies the camera `gate_role`, and opens or closes a `vehicle_sessions` row. The row keeps the track that recorded each side (`entry_session_id` / `exit_session_id`, the first one wins), so the API can report how long the vehicle stood at the camera from the track's `started_at` / `ended_at`. While a track is open the worker also writes its last sighting to `event_sessions.last_seen_at`, at most once every 3 s per track (`lastSeenWriteSeconds`, not per frame), so the dashboard can count "at the gate for 6 s so far" and the count stops when the vehicle leaves instead of running on until the track closes.
5. **Session end:** when the Redis key expires, the session is closed with `UpdateSession(sessionID, endedAt, duration, peakConfidence, frameCount)`; the snapshot path is kept.
6. **Cleanup:** a background job deletes snapshot files older than `SNAPSHOT_RETENTION_DAYS` (default 7) every `SNAPSHOT_CLEANUP_INTERVAL_HOURS` (default 24). The dashboard shows "Image expired" for missing files.

Per-frame detections are not stored. The former `detection_frames` table was dropped to avoid constant disk writes on edge storage.

## Dependencies
RabbitMQ (input), Redis (session state), PostgreSQL (`event_sessions`, `vehicle_sessions`), the `/media` volume.
