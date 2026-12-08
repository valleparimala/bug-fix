BEGIN;

-- Where the vehicle is in the entry/exit snapshot, as percentages of the frame ({"x","y","w","h"}),
-- so the dashboard can show the vehicle instead of the whole scene. The archiver also adds these
-- columns at start-up for databases created before this file existed.
ALTER TABLE vehicle_sessions
    ADD COLUMN IF NOT EXISTS entry_box JSONB,
    ADD COLUMN IF NOT EXISTS exit_box  JSONB;

COMMIT;
