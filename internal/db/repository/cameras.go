package repository

import (
	"context"
	"fmt"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
	"github.com/jackc/pgx/v5/pgxpool"
)

type CameraRepo struct {
	db *pgxpool.Pool
}

func NewCameraRepo(db *pgxpool.Pool) *CameraRepo {
	return &CameraRepo{db: db}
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

func (r *CameraRepo) Create(ctx context.Context, c *models.Camera) error {

	if c.GateRole == "" {
		c.GateRole = "general"
	}
	return r.db.QueryRow(ctx, `
		INSERT INTO cameras (name, rtsp_url, ai_rtsp_url, location, status, fps_target, gate_role)
		VALUES ($1, $2, $3, $4, $5, $6, $7)
		RETURNING id, created_at, updated_at`,
		c.Name, c.RTSPURL, c.AIRTSPURL, c.Location, c.Status, c.FPSTarget, c.GateRole).
		Scan(&c.ID, &c.CreatedAt, &c.UpdatedAt)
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
func (r *CameraRepo) UpdateStatus(ctx context.Context, id uuid.UUID, status string) error {
	_, err := r.db.Exec(ctx,
		`UPDATE cameras SET status = $1, updated_at = now() WHERE id = $2 AND deleted_at IS NULL`, status, id)
	return err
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
