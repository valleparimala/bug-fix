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
    raw_detections    JSONB,                          -- Full detections JSON payload for this frame
    PRIMARY KEY (frame_id, captured_at)
);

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