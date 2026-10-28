-- Sentinel AI – Initial Schema
-- Run with: psql "$DATABASE_URL" -f migrations/001_initial.sql

BEGIN;

CREATE EXTENSION IF NOT EXISTS "pgcrypto";

-- ── Cameras ──────────────────────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS cameras (
    id         UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
    name       TEXT        NOT NULL,
    rtsp_url   TEXT        NOT NULL,
    ai_rtsp_url TEXT       NOT NULL DEFAULT '',   -- low-res stream for the AI (ONVIF sub stream); '' = edge derives it
    location   TEXT        NOT NULL DEFAULT '',
    status     TEXT        NOT NULL DEFAULT 'inactive'
                           CHECK (status IN ('active','inactive','error')),
    fps_target INT         NOT NULL DEFAULT 5,
    gate_role VARCHAR(20) DEFAULT 'none',
    deleted_at TIMESTAMPTZ DEFAULT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- ── Detection Zones ──────────────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS zones (
    id         UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
    camera_id  UUID        NOT NULL REFERENCES cameras(id) ON DELETE CASCADE,
    name       TEXT        NOT NULL,
    polygon    JSONB       NOT NULL,           -- [[x,y], ...]
    zone_type  TEXT        NOT NULL DEFAULT 'perimeter'
                           CHECK (zone_type IN ('perimeter','restricted','count_zone')),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- -- ── Events (AI-detected situations) ─────────────────────────────────────────
-- -- Will be converted to a hypertable in 002_timescale.sql
-- CREATE TABLE IF NOT EXISTS events (
--     id          UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
--     camera_id   UUID        NOT NULL REFERENCES cameras(id) ON DELETE CASCADE,
--     event_type  TEXT        NOT NULL,
--     severity    TEXT        NOT NULL DEFAULT 'medium'
--                             CHECK (severity IN ('low','medium','high','critical')),
--     confidence  FLOAT       NOT NULL,
--     status      TEXT        NOT NULL DEFAULT 'new'
--                             CHECK (status IN ('new','acknowledged','resolved','false_positive')),
--     frame_path  TEXT,
--     clip_path   TEXT,
--     metadata    JSONB,
--     occurred_at TIMESTAMPTZ NOT NULL,
--     created_at  TIMESTAMPTZ NOT NULL DEFAULT now()
-- );

-- ── Event Sessions (Parent Table) ────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS event_sessions (
    session_id        UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    camera_id         UUID NOT NULL REFERENCES cameras(id) ON DELETE CASCADE,
    class_name        TEXT NOT NULL,
    severity          TEXT NOT NULL DEFAULT 'warning'
                      CHECK (severity IN ('low', 'warning', 'critical')),
    status            TEXT NOT NULL DEFAULT 'active'  -- active | cooling_down | closed
                      CHECK (status IN ('active', 'cooling_down', 'closed')),
    started_at        TIMESTAMPTZ NOT NULL,
    ended_at          TIMESTAMPTZ,
    duration_seconds  NUMERIC(10, 3),
    peak_confidence   NUMERIC(5, 4),
    frame_count       INTEGER NOT NULL DEFAULT 0,
    thumbnail_key     TEXT,                           -- local path of the cover JPEG (/media/snapshots/...)
    metadata          JSONB,                          -- Situations array, tags, custom parameters
    created_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

-- CREATE INDEX IF NOT EXISTS idx_events_camera_occurred ON events (camera_id, occurred_at DESC);
-- CREATE INDEX IF NOT EXISTS idx_events_type            ON events (event_type);
-- CREATE INDEX IF NOT EXISTS idx_events_status          ON events (status);

-- -- ── Raw Detections per Event ─────────────────────────────────────────────────
-- CREATE TABLE IF NOT EXISTS detections (
--     id          UUID  PRIMARY KEY DEFAULT gen_random_uuid(),
--     event_id    UUID  NOT NULL REFERENCES events(id) ON DELETE CASCADE,
--     class_name  TEXT  NOT NULL,
--     confidence  FLOAT NOT NULL,
--     bbox_x      INT   NOT NULL,
--     bbox_y      INT   NOT NULL,
--     bbox_w      INT   NOT NULL,
--     bbox_h      INT   NOT NULL,
--     track_id    INT
-- );

-- ── Detection Frames (Child Hypertable) ───────────────────────────────────────
-- Composite primary key is required by TimescaleDB to enforce uniqueness on the partition key
CREATE TABLE IF NOT EXISTS detection_frames (
    frame_id          UUID DEFAULT gen_random_uuid(),
    session_id        UUID NOT NULL REFERENCES event_sessions(session_id) ON DELETE CASCADE,
    camera_id         UUID NOT NULL REFERENCES cameras(id) ON DELETE CASCADE,
    captured_at       TIMESTAMPTZ NOT NULL,           -- original frame timestamp
    sequence_num      INTEGER NOT NULL,               -- Ordering within this specific session
    bbox_x            NUMERIC(6, 3) NOT NULL,
    bbox_y            NUMERIC(6, 3) NOT NULL,
    bbox_w            NUMERIC(6, 3) NOT NULL,
    bbox_h            NUMERIC(6, 3) NOT NULL,
    confidence        NUMERIC(5, 4) NOT NULL,
    frame_key         TEXT,                           -- MinIO storage key for this specific JPEG frame
    raw_detections    JSONB,                          -- Full detections JSON payload for this frame
    PRIMARY KEY (frame_id, captured_at)
);

-- ── Alert Rules ──────────────────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS alert_rules (
    id             UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
    name           TEXT        NOT NULL,
    event_types    TEXT[]      NOT NULL,
    camera_ids     UUID[],                 -- NULL = all cameras
    min_confidence FLOAT       NOT NULL DEFAULT 0.6,
    cooldown_secs  INT         NOT NULL DEFAULT 300,
    enabled        BOOLEAN     NOT NULL DEFAULT true,
    actions        JSONB       NOT NULL DEFAULT '{}'::jsonb,
    created_at     TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- ── Alert Dispatch Log ───────────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS alert_log (
    id       UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
    rule_id  UUID        NOT NULL REFERENCES alert_rules(id) ON DELETE CASCADE,
    event_id UUID        NOT NULL REFERENCES event_sessions(session_id) ON DELETE CASCADE,
    status   TEXT        NOT NULL CHECK (status IN ('sent','failed','suppressed')),
    sent_at  TIMESTAMPTZ NOT NULL DEFAULT now(),
    error    TEXT
);

-- ── Stream Health (time-series) ──────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS stream_health (
    id          UUID        DEFAULT gen_random_uuid(),
    camera_id   UUID        NOT NULL REFERENCES cameras(id) ON DELETE CASCADE,
    fps_actual  FLOAT,
    status      TEXT        NOT NULL CHECK (status IN ('ok','degraded','down')),
    recorded_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (id, recorded_at)
);

-- ── Users & RBAC ─────────────────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS users (
    id            UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
    username      TEXT        NOT NULL UNIQUE,
    email         TEXT        NOT NULL UNIQUE,
    password_hash TEXT        NOT NULL,
    role          TEXT        NOT NULL DEFAULT 'operator'
                              CHECK (role IN ('operator','supervisor','admin','auditor')),
    active        BOOLEAN     NOT NULL DEFAULT true,
    created_at    TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- ── Audit Log ────────────────────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS audit_log (
    id          UUID        PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id     UUID        REFERENCES users(id) ON DELETE SET NULL,
    action      TEXT        NOT NULL,
    target_type TEXT,
    target_id   UUID,
    details     JSONB,
    created_at  TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- ── System Settings ─────────────────────────────────────────────────
CREATE TABLE IF NOT EXISTS system_settings (
    id SERIAL PRIMARY KEY,
    config JSONB NOT NULL,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

INSERT INTO system_settings (id, config) VALUES (
    1,
    '{
        "CONF_BASE": 0.5,
        "CONF_PPE": 0.4,
        "CONF_FIRESMOKE": 0.35,
        "CONF_FIGHT": 0.5,
        "NUM_PEOPLE_CROWD": 5,
        "MIN_EVENT_FRAMES": 5,
        "JPEG_QUALITY": 5,
        "MIN_ARCHIVE_SEVERITY": "critical",
        "FRAME_RETENTION_DAYS": 7,
        "CLIP_RETENTION_DAYS": 30
    }'::jsonb
) ON CONFLICT (id) DO NOTHING;

-- Table for Enterprise Gate Access & ALPR Logging
CREATE TABLE IF NOT EXISTS vehicle_sessions (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    vehicle_type TEXT,
    plate_number TEXT NOT NULL,
    authorization_status TEXT NOT NULL,
    entry_camera_id UUID REFERENCES cameras(id) ON DELETE SET NULL,
    exit_camera_id UUID REFERENCES cameras(id) ON DELETE SET NULL,
    entry_zone_id UUID,
    exit_zone_id UUID,
    entry_time TIMESTAMPTZ ,
    exit_time TIMESTAMPTZ,
    session_status TEXT NOT NULL DEFAULT 'OPEN',
    entry_image TEXT,
    exit_image TEXT,
    created_at TIMESTAMPTZ DEFAULT NOW(),
    updated_at TIMESTAMPTZ DEFAULT NOW()
);

COMMIT;