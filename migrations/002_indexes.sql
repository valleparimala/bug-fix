BEGIN;

-- ── Secondary Indexes for Performance ─────────────────────────────────────
CREATE INDEX IF NOT EXISTS idx_event_sessions_camera_time
    ON event_sessions (camera_id, started_at DESC);

CREATE INDEX IF NOT EXISTS idx_event_sessions_class_status
    ON event_sessions (class_name, status) WHERE status = 'active';

CREATE INDEX IF NOT EXISTS idx_vehicle_sessions_active ON vehicle_sessions (plate_number, session_status, entry_time);
CREATE EXTENSION IF NOT EXISTS fuzzystrmatch;
COMMIT;
