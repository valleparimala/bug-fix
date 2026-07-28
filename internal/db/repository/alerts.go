package repository

import (
	"context"
	"fmt"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
	"github.com/jackc/pgx/v5/pgxpool"
)

type AlertRepo struct {
	db *pgxpool.Pool
}

func NewAlertRepo(db *pgxpool.Pool) *AlertRepo {
	return &AlertRepo{db: db}
}

func (r *AlertRepo) ListRules(ctx context.Context) ([]models.AlertRule, error) {
	rows, err := r.db.Query(ctx, `
		SELECT id, name, event_types, camera_ids, min_confidence,
		       cooldown_secs, enabled, actions, created_at
		FROM alert_rules WHERE enabled = true ORDER BY name`)
	if err != nil {
		return nil, fmt.Errorf("list alert rules: %w", err)
	}
	defer rows.Close()

	var rules []models.AlertRule
	for rows.Next() {
		var ar models.AlertRule
		if err := rows.Scan(&ar.ID, &ar.Name, &ar.EventTypes, &ar.CameraIDs,
			&ar.MinConfidence, &ar.CooldownSecs, &ar.Enabled,
			&ar.Actions, &ar.CreatedAt); err != nil {
			return nil, err
		}
		rules = append(rules, ar)
	}
	return rules, rows.Err()
}

func (r *AlertRepo) CreateRule(ctx context.Context, rule *models.AlertRule) error {
	return r.db.QueryRow(ctx, `
		INSERT INTO alert_rules (name, event_types, camera_ids, min_confidence,
		                         cooldown_secs, enabled, actions)
		VALUES ($1,$2,$3,$4,$5,$6,$7)
		RETURNING id, created_at`,
		rule.Name, rule.EventTypes, rule.CameraIDs, rule.MinConfidence,
		rule.CooldownSecs, rule.Enabled, rule.Actions).
		Scan(&rule.ID, &rule.CreatedAt)
}

func (r *AlertRepo) LogAlert(ctx context.Context, log *models.AlertLog) error {
	return r.db.QueryRow(ctx, `
		INSERT INTO alert_log (rule_id, event_id, status, error)
		VALUES ($1,$2,$3,$4)
		RETURNING id, sent_at`,
		log.RuleID, log.EventID, log.Status, log.Error).
		Scan(&log.ID, &log.SentAt)
}

func (r *AlertRepo) LastAlertTime(ctx context.Context, ruleID uuid.UUID) (*models.AlertLog, error) {
	var al models.AlertLog
	err := r.db.QueryRow(ctx, `
		SELECT id, rule_id, event_id, status, sent_at
		FROM alert_log WHERE rule_id = $1 AND status = 'sent'
		ORDER BY sent_at DESC LIMIT 1`, ruleID).
		Scan(&al.ID, &al.RuleID, &al.EventID, &al.Status, &al.SentAt)
	if err != nil {
		return nil, err
	}
	return &al, nil
}
