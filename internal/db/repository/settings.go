package repository

import (
	"context"

	"github.com/jackc/pgx/v5/pgxpool"
)

type SettingsRepo struct {
	db *pgxpool.Pool
}

func NewSettingsRepo(db *pgxpool.Pool) *SettingsRepo {
	return &SettingsRepo{db: db}
}

// Get queries the JSON config from PostgreSQL
func (r *SettingsRepo) Get(ctx context.Context) ([]byte, error) {
	var configData []byte
	err := r.db.QueryRow(ctx, "SELECT config FROM system_settings WHERE id = 1").Scan(&configData)
	if err != nil {
		return nil, err
	}
	return configData, nil
}

// Update writes the updated JSON config back to PostgreSQL
func (r *SettingsRepo) Update(ctx context.Context, configJSON []byte) error {
	_, err := r.db.Exec(ctx, "UPDATE system_settings SET config = $1, updated_at = NOW() WHERE id = 1", configJSON)
	return err
}
