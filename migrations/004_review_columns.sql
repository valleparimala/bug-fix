BEGIN;

-- Review queue: who read a plate when the operator typed it, and who reviewed a prolonged or
-- orphan visit. The archiver also adds these at start-up for databases created before this file.
ALTER TABLE vehicle_sessions
    ADD COLUMN IF NOT EXISTS entry_read_by TEXT,
    ADD COLUMN IF NOT EXISTS exit_read_by  TEXT,
    ADD COLUMN IF NOT EXISTS reviewed_by   TEXT,
    ADD COLUMN IF NOT EXISTS reviewed_at   TIMESTAMPTZ;

COMMIT;
