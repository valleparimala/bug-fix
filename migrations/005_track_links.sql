BEGIN;

-- Which track (event_sessions.session_id) recorded each side of a visit, so the dashboard can show how
-- long the vehicle stood in front of the camera (the track's first to last sighting). The archiver
-- also adds these at start-up for databases created before this file.
ALTER TABLE vehicle_sessions
    ADD COLUMN IF NOT EXISTS entry_session_id UUID,
    ADD COLUMN IF NOT EXISTS exit_session_id  UUID;

-- When the track last saw the vehicle, written by the archiver while the track is open (at most once
-- every few seconds per track). A track only closes 90 s after its last sighting, so this is what
-- lets the dashboard count "at the gate for 6 s so far" without running on after the vehicle has left.
ALTER TABLE event_sessions
    ADD COLUMN IF NOT EXISTS last_seen_at TIMESTAMPTZ;

COMMIT;
