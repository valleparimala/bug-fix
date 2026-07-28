# 2.2 PostgreSQL & TimescaleDB Database Architecture

This document details the database architecture of Sentinel-AI, which relies on a hybrid relational and time-series model powered by PostgreSQL and the TimescaleDB extension.

---

## 1. Architectural Overview

The database engine is split into two distinct storage patterns:
1. **Relational / Transactional Storage (Standard PostgreSQL):** Tracks slowly changing metadata, administrative resources, and application state. This includes cameras, alert rules, user access lists, system configurations, and parent event sessions.
2. **Time-Series / Partitioned Storage (TimescaleDB Hypertables):** Handles the high-frequency ingestion of frame coordinates, object bounding boxes, and camera stream metrics. Converting these high-volume tables into hypertables prevents performance degradation as the database grows.

```
       ┌────────────────────────────────────────────────────────┐
       │                 PostgreSQL (PG16 Engine)               │
       │                                                        │
       │  [cameras] ───◄ [zones]                                │
       │      │                                                 │
       │      ├───◄ [system_settings]                           │
       │      │                                                 │
       │      └───◄ [event_sessions] (Parent Metadata)          │
       └───────────────────────┬────────────────────────────────┘
                               │
                               ▼ (1-to-Many Session Reference)
       ┌────────────────────────────────────────────────────────┐
       │                TimescaleDB Partitioning                │
       │                                                        │
       │  [detection_frames] (Hypertable: 1-Day Chunks)         │
       │  [stream_health]    (Hypertable: 1-Day Chunks)         │
       └────────────────────────────────────────────────────────┘
```

---

## 2. Table Schemas & Relational Design

The database schema is initialized via `001_initial.sql` and modified for time-series operations by `002_timescale.sql`.

#### `cameras`
Stores configuration parameters for connected video inputs.
* **Fields:**
  * `id` (`UUID`, Primary Key, Defaults to `gen_random_uuid()`)
  * `name` (`TEXT`, Not Null)
  * `rtsp_url` (`TEXT`, Not Null)
  * `location` (`TEXT`, Default `''`)
  * `status` (`TEXT`, Checked for values `active`, `inactive`, `error`)
  * `fps_target` (`INT`, Default `5`)
  * `created_at` / `updated_at` (`TIMESTAMPTZ`, Default `now()`)

_The platform uses a **Parent-Child** session architecture. Instead of saving an independent database row for every individual frame detection, occurrences are grouped into **Sessions**._

#### `event_sessions` (Parent Table)
Tracks the lifecycle of an active AI detection state (e.g., a loitering vehicle, a crowd gathering, or a fire outbreak).
* **Fields:**
  * `session_id` (`UUID`, Primary Key)
  * `camera_id` (`UUID`, Foreign Key pointing to `cameras(id)` on delete cascade)
  * `class_name` (`TEXT`, Not Null) — resolved category name (e.g., `crowd`, `fight`)
  * `severity` (`TEXT`, Checked for `low`, `warning`, `critical`)
  * `status` (`TEXT`, Checked for `active`, `cooling_down`, `closed`)
  * `started_at` (`TIMESTAMPTZ`, Not Null)
  * `ended_at` (`TIMESTAMPTZ`, Nullable)
  * `duration_seconds` (`NUMERIC(10,3)`)
  * `peak_confidence` (`NUMERIC(5,4)`) — maximum confidence registered across the session
  * `frame_count` (`INTEGER`, Default `0`)
  * `thumbnail_key` (`TEXT`, Nullable) — key for the representative cover JPEG in MinIO
  * `clip_key` (`TEXT`, Nullable) — S3 URI pointing to the compiled MP4 video clip in MinIO
  * `metadata` (`JSONB`, Nullable) — extra parameters (e.g., list of concurrently active classes)
  * `created_at` (`TIMESTAMPTZ`)

#### `detection_frames` (Child Table)
Records coordinate logs and classification breakdowns for every frame associated with an active event session.
* **Fields:**
  * `frame_id` (`UUID`, Defaults to `gen_random_uuid()`)
  * `session_id` (`UUID`, Foreign Key pointing to `event_sessions(session_id)` on delete cascade)
  * `camera_id` (`UUID`, Foreign Key pointing to `cameras(id)` on delete cascade)
  * `captured_at` (`TIMESTAMPTZ`, Not Null) — partition key
  * `sequence_num` (`INTEGER`, Not Null) — incremental frame count within the session
  * `bbox_x` / `bbox_y` / `bbox_w` / `bbox_h` (`NUMERIC(6,3)`, Not Null) — bounding box values
  * `confidence` (`NUMERIC(5,4)`, Not Null)
  * `frame_key` (`TEXT`, Nullable) — link to the raw JPEG inside MinIO S3
  * `raw_detections` (`JSONB`, Nullable) — complete raw detection metadata array
* **Primary Key:** Composite key `(frame_id, captured_at)`. TimescaleDB requires that the primary key of a hypertable include the partitioning time column.

#### `system_settings`
A single-row configuration registry parsed by application microservices to dynamically update parameters at runtime.
* **Fields:**
  * `id` (`SERIAL`, Primary Key)
  * `config` (`JSONB`, Not Null) — stores JSON mappings for parameters like confidence levels, JPEG quality, and data retention windows.
  * `updated_at` (`TIMESTAMPTZ`, Default `now()`)

---

## 3. Unutilized Database Tables

The following tables exist in the schema script definitions (`001_initial.sql`) but are **unutilized** by the core runtimes because their corresponding modules (e.g., Alerting, Authentication, Audit, and Health metrics) have not been implemented.

#### `zones`
Represents spatial bounding lines or regions mapped onto a camera's field of view.
* **Fields:**
  * `id` (`UUID`, Primary Key)
  * `camera_id` (`UUID`, Foreign Key pointing to `cameras(id)` on delete cascade)
  * `name` (`TEXT`, Not Null)
  * `polygon` (`JSONB`, Not Null) — Stores coordinate arrays `[[x1, y1], [x2, y2], ...]`
  * `zone_type` (`TEXT`, Checked for `perimeter`, `restricted`, `count_zone`)
  * `created_at` (`TIMESTAMPTZ`)

#### `alert_rules`
Defines operational alerting rules and notification paths.
* **Fields:**
  * `id` (`UUID`, Primary Key)
  * `name` (`TEXT`, Not Null)
  * `event_types` (`TEXT[]`, Not Null) — array of triggers (e.g., `['fight', 'fire']`)
  * `camera_ids` (`UUID[]`, Nullable) — null allows targeting of all cameras
  * `min_confidence` (`FLOAT`, Default `0.6`)
  * `cooldown_secs` (`INT`, Default `300`)
  * `enabled` (`BOOLEAN`, Default `true`)
  * `actions` (`JSONB`, Default `'{}'::jsonb`) — channels like emails or webhooks
  * `created_at` (`TIMESTAMPTZ`)

#### `alert_log`
Keeps track of executed notifications and logging outcomes.
* **Fields:**
  * `id` (`UUID`, Primary Key)
  * `rule_id` (`UUID`, Foreign Key pointing to `alert_rules(id)` on delete cascade)
  * `event_id` (`UUID`, Foreign Key pointing to `event_sessions(session_id)` on delete cascade)
  * `status` (`TEXT`, Checked for values `sent`, `failed`, `suppressed`)
  * `sent_at` (`TIMESTAMPTZ`)
  * `error` (`TEXT`, Nullable)

#### `users`
Retains credentials and administrative RBAC properties.
* **Fields:**
  * `id` (`UUID`, Primary Key)
  * `username` (`TEXT`, Not Null, Unique)
  * `email` (`TEXT`, Not Null, Unique)
  * `password_hash` (`TEXT`, Not Null) — omitted from JSON responses
  * `role` (`TEXT`, Default `operator`, Checked for `operator`, `supervisor`, `admin`, `auditor`)
  * `active` (`BOOLEAN`, Default `true`)
  * `created_at` (`TIMESTAMPTZ`)

#### `audit_log`
Maintains operational compliance logs.
* **Fields:**
  * `id` (`UUID`, Primary Key)
  * `user_id` (`UUID`, Foreign Key pointing to `users(id)` on delete set null)
  * `action` (`TEXT`, Not Null)
  * `target_type` (`TEXT`, Nullable)
  * `target_id` (`UUID`, Nullable)
  * `details` (`JSONB`, Nullable)
  * `created_at` (`TIMESTAMPTZ`)

#### `stream_health` (Time-Series Table)
Logs actual camera streaming frame rates and connection parameters.
* **Fields:**
  * `id` (`UUID`, Default `gen_random_uuid()`)
  * `camera_id` (`UUID`, Foreign Key pointing to `cameras(id)` on delete cascade)
  * `fps_actual` (`FLOAT`, Nullable)
  * `status` (`TEXT`, Checked for `ok`, `degraded`, `down`)
  * `recorded_at` (`TIMESTAMPTZ`, Not Null)
* **Primary Key:** Composite key `(id, recorded_at)` (TimescaleDB hypertable constraint).

---

## 4. TimescaleDB Partitioning & Hypertables

To prevent index bloat and ensure fast query execution as database tables grow, time-series tables are partitioned into discrete chunks.

```sql
-- Convert standard tables to TimescaleDB hypertables
SELECT create_hypertable('detection_frames', 'captured_at', chunk_time_interval => INTERVAL '1 day', if_not_exists => TRUE);
SELECT create_hypertable('stream_health', 'recorded_at', chunk_time_interval => INTERVAL '1 day', if_not_exists => TRUE);
```

### Hypertable Partitioning Configuration
* **`detection_frames`:** Partitioned along the `captured_at` timestamp into **1-day chunks**. Any write or read targeting a specific date range is isolated to the relevant partition, avoiding global index scans.
* **`stream_health`:** Partitioned along the `recorded_at` timestamp into **1-day chunks** to record health and framerate telemetry metrics.

---

## 5. Query Performance Optimizations (not utilized)

Indexes are configured to support common read operations from the API and dashboard.

### 1. Active Event Scanning
```sql
CREATE INDEX IF NOT EXISTS idx_event_sessions_class_status 
    ON event_sessions (class_name, status) WHERE status = 'active';
```
* **Purpose:** Speeds up the polling and updates of active, unclosed event sessions by filtering out finished historical entries.

### 2. Temporal Analysis of Camera Metrics
```sql
CREATE INDEX IF NOT EXISTS idx_event_sessions_camera_time 
    ON event_sessions (camera_id, started_at DESC);
```
* **Purpose:** Speeds up loading historical logs for a specific camera view by organizing files by date.

### 3. Session Frame Interpolation
```sql
CREATE INDEX IF NOT EXISTS idx_detection_frames_session 
    ON detection_frames (session_id, sequence_num);
```
* **Purpose:** Speeds up loading frame coordinates for MP4 generation or path visualization by ordering frames by session ID and sequence number.

---

## 6. Automated Data Retention Policies

To prevent disk saturation, TimescaleDB automatically drops expired data partitions (chunks) rather than executing expensive row-by-row deletions.

```sql
-- Drops partitioned chunks older than 30 days
SELECT add_retention_policy('detection_frames', INTERVAL '30 days', if_not_exists => TRUE);
SELECT add_retention_policy('stream_health', INTERVAL '30 days', if_not_exists => TRUE);
```

* **Policy Scope:** Chunk dropping applies exclusively to time-series tables (`detection_frames` and `stream_health`). 
* **Transactional Preservation:** Parent metadata rows inside standard PostgreSQL tables (like `event_sessions` or `alert_log`) remain intact. This ensures historical statistics (such as count and duration) are preserved, even after the raw frame coordinate logs are cleared.