BEGIN;

CREATE EXTENSION IF NOT EXISTS "timescaledb" CASCADE;

-- ── Convert Time-Series Tables to TimescaleDB Hypertables ─────────────────
SELECT create_hypertable('detection_frames', 'captured_at', chunk_time_interval => INTERVAL '1 day', if_not_exists => TRUE);

SELECT create_hypertable('stream_health', 'recorded_at', chunk_time_interval => INTERVAL '1 day', if_not_exists => TRUE);

-- ── Secondary Indexes for Performance ─────────────────────────────────────
CREATE INDEX IF NOT EXISTS idx_detection_frames_session 
    ON detection_frames (session_id, sequence_num);

CREATE INDEX IF NOT EXISTS idx_event_sessions_camera_time 
    ON event_sessions (camera_id, started_at DESC);

CREATE INDEX IF NOT EXISTS idx_event_sessions_class_status 
    ON event_sessions (class_name, status) WHERE status = 'active';

-- ── Automated Data Retention Policies (From 002_timescale.sql) ──────────
-- Automatically drop partitioned child frames older than 30 days (saves disk space)
SELECT add_retention_policy('detection_frames', INTERVAL '30 days', if_not_exists => TRUE);

-- Automatically drop stream health metrics older than 30 days
SELECT add_retention_policy('stream_health', INTERVAL '30 days', if_not_exists => TRUE);

CREATE INDEX IF NOT EXISTS idx_vehicle_sessions_active ON vehicle_sessions (plate_number, session_status, entry_time);
CREATE EXTENSION IF NOT EXISTS fuzzystrmatch;
COMMIT;