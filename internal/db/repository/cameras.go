package repository

import (
	"context"
	"errors"
	"fmt"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgxpool"
)

// Camera status values. Only an active camera is read and analysed by the edge; a camera found by
// NVR discovery starts inactive until the operator switches it on.
const (
	CameraActive   = "active"
	CameraInactive = "inactive"
)

var (
	// ErrActiveLimit refuses switching on a camera when MAX_ACTIVE_CAMERAS are already on.
	ErrActiveLimit    = errors.New("active camera limit reached")
	ErrCameraNotFound = errors.New("camera not found")
)

// activeLimitLock is the pg_advisory_xact_lock key taken by every change that switches a camera on,
// so two requests can never both see room for the last one. Any fixed number works.
const activeLimitLock = 7340221

type CameraRepo struct {
	db        *pgxpool.Pool
	maxActive int // 0 = no limit
}

func NewCameraRepo(db *pgxpool.Pool) *CameraRepo {
	return &CameraRepo{db: db}
}

// WithActiveLimit caps how many cameras may be active at once (0 = no limit).
func (r *CameraRepo) WithActiveLimit(n int) *CameraRepo {
	if n < 0 {
		n = 0
	}
	r.maxActive = n
	return r
}

// ActiveLimit is the cap set by WithActiveLimit (0 = no limit).
func (r *CameraRepo) ActiveLimit() int { return r.maxActive }

// CountActive returns how many cameras are switched on.
func (r *CameraRepo) CountActive(ctx context.Context) (int, error) {
	var n int
	err := r.db.QueryRow(ctx, `SELECT count(*) FROM cameras WHERE status = 'active' AND deleted_at IS NULL`).Scan(&n)
	if err != nil {
		return 0, fmt.Errorf("count active cameras: %w", err)
	}
	return n, nil
}

// withRoomForActive runs fn in a transaction once it is sure one more camera may be active: under
// the advisory lock, fewer than maxActive cameras other than `self` are active. Without a limit it
// only runs fn.
func (r *CameraRepo) withRoomForActive(ctx context.Context, self uuid.UUID, fn func(tx pgx.Tx) error) error {
	tx, err := r.db.Begin(ctx)
	if err != nil {
		return fmt.Errorf("camera limit: %w", err)
	}
	defer func() { _ = tx.Rollback(ctx) }()
	if r.maxActive > 0 {
		if _, err := tx.Exec(ctx, `SELECT pg_advisory_xact_lock($1)`, activeLimitLock); err != nil {
			return fmt.Errorf("camera limit: lock: %w", err)
		}
		var others int
		if err := tx.QueryRow(ctx, `SELECT count(*) FROM cameras
			WHERE status = 'active' AND deleted_at IS NULL AND id <> $1`, self).Scan(&others); err != nil {
			return fmt.Errorf("camera limit: count: %w", err)
		}
		if others >= r.maxActive {
			return ErrActiveLimit
		}
	}
	if err := fn(tx); err != nil {
		return err
	}
	return tx.Commit(ctx)
}

func (r *CameraRepo) List(ctx context.Context) ([]models.Camera, error) {
	rows, err := r.db.Query(ctx, `
		SELECT id, name, rtsp_url, ai_rtsp_url, location, status, fps_target,gate_role, created_at, updated_at
		FROM cameras WHERE deleted_at IS NULL ORDER BY name`)
	if err != nil {
		return nil, fmt.Errorf("list cameras: %w", err)
	}
	defer rows.Close()

	cams := []models.Camera{} // never nil: an empty list must encode as [], not null
	for rows.Next() {
		var c models.Camera
		var gateRole *string
		if err := rows.Scan(&c.ID, &c.Name, &c.RTSPURL, &c.AIRTSPURL, &c.Location, &c.Status,
			&c.FPSTarget, &gateRole, &c.CreatedAt, &c.UpdatedAt); err != nil {
			return nil, err
		}
		if gateRole != nil {c.GateRole = *gateRole} else {c.GateRole = "general"}
		cams = append(cams, c)
	}
	return cams, rows.Err()
}

// ClearAIStreams empties every ai_rtsp_url: the AI reads the main stream (rtsp_url), so a sub-stream left
// by an earlier ONVIF import would silently win over it. Returns how many cameras were changed.
func (r *CameraRepo) ClearAIStreams(ctx context.Context) (int64, error) {
	tag, err := r.db.Exec(ctx, `UPDATE cameras SET ai_rtsp_url = '', updated_at = now() WHERE ai_rtsp_url <> ''`)
	if err != nil {
		return 0, fmt.Errorf("clear ai streams: %w", err)
	}
	return tag.RowsAffected(), nil
}

func (r *CameraRepo) Get(ctx context.Context, id uuid.UUID) (*models.Camera, error) {
	var c models.Camera
	var gateRole *string
	err := r.db.QueryRow(ctx, `
		SELECT id, name, rtsp_url, ai_rtsp_url, location, status, fps_target,gate_role, created_at, updated_at
		FROM cameras WHERE id = $1 AND deleted_at IS NULL`, id).
		Scan(&c.ID, &c.Name, &c.RTSPURL, &c.AIRTSPURL, &c.Location, &c.Status,
			&c.FPSTarget, &gateRole, &c.CreatedAt, &c.UpdatedAt)
	if err != nil {
		return nil, fmt.Errorf("get camera: %w", err)
	}
	if gateRole != nil { c.GateRole = *gateRole } else { c.GateRole = "general" }
	return &c, nil
}

// Create inserts a camera. An active one counts against the limit (ErrActiveLimit when it is full).
func (r *CameraRepo) Create(ctx context.Context, c *models.Camera) error {

	if c.GateRole == "" {
		c.GateRole = "general"
	}
	const insert = `
		INSERT INTO cameras (name, rtsp_url, ai_rtsp_url, location, status, fps_target, gate_role)
		VALUES ($1, $2, $3, $4, $5, $6, $7)
		RETURNING id, created_at, updated_at`
	args := []any{c.Name, c.RTSPURL, c.AIRTSPURL, c.Location, c.Status, c.FPSTarget, c.GateRole}
	if c.Status != CameraActive {
		return r.db.QueryRow(ctx, insert, args...).Scan(&c.ID, &c.CreatedAt, &c.UpdatedAt)
	}
	return r.withRoomForActive(ctx, uuid.Nil, func(tx pgx.Tx) error {
		return tx.QueryRow(ctx, insert, args...).Scan(&c.ID, &c.CreatedAt, &c.UpdatedAt)
	})
}

// Update allows admins to edit the camera configuration from the React Dashboard
func (r *CameraRepo) Update(ctx context.Context, c *models.Camera) error {
	if c.GateRole == "" {
		c.GateRole = "general"
	}

	_, err := r.db.Exec(ctx, `
		UPDATE cameras SET name = $1, rtsp_url = $2, ai_rtsp_url = $3, location = $4, fps_target = $5, gate_role = $6,
        updated_at = now()
		WHERE id = $7 AND deleted_at IS NULL`,
		c.Name, c.RTSPURL, c.AIRTSPURL, c.Location, c.FPSTarget, c.GateRole, c.ID)

	return err
}
// SetActive switches a camera on (the edge starts analysing it within a few seconds) or off.
// Switching on respects the limit (ErrActiveLimit); an unknown camera is ErrCameraNotFound.
func (r *CameraRepo) SetActive(ctx context.Context, id uuid.UUID, active bool) error {
	const update = `UPDATE cameras SET status = $1, updated_at = now() WHERE id = $2 AND deleted_at IS NULL`
	if !active {
		tag, err := r.db.Exec(ctx, update, CameraInactive, id)
		if err != nil {
			return fmt.Errorf("switch camera off: %w", err)
		}
		if tag.RowsAffected() == 0 {
			return ErrCameraNotFound
		}
		return nil
	}
	return r.withRoomForActive(ctx, id, func(tx pgx.Tx) error {
		tag, err := tx.Exec(ctx, update, CameraActive, id)
		if err != nil {
			return fmt.Errorf("switch camera on: %w", err)
		}
		if tag.RowsAffected() == 0 {
			return ErrCameraNotFound
		}
		return nil
	})
}

func (r *CameraRepo) Delete(ctx context.Context, id uuid.UUID) error {
	_, err := r.db.Exec(ctx, `DELETE FROM cameras WHERE id = $1 AND deleted_at IS NULL`, id)
	if err != nil {
		return fmt.Errorf("delete master camera: %w", err)
	}
	return err
}
// SoftDelete marks a camera as deleted without breaking foreign keys
func (r *CameraRepo) SoftDelete(ctx context.Context, id uuid.UUID) error {
	_, err := r.db.Exec(ctx,
		`UPDATE cameras SET deleted_at = NOW(), updated_at = NOW() WHERE id = $1 AND deleted_at IS NULL`, id)
	return err
}
