package alerting

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"log/slog"
	"net/http"
	"net/smtp"
	"strings"
	"time"

	"github.com/hanyaa/sentinel-ai/internal/models"
)

type SMTPConfig struct {
	Host     string
	Port     int
	User     string
	Pass     string
	From     string
}

type Dispatcher struct {
	smtp       SMTPConfig
	httpClient *http.Client
}

func NewDispatcher(smtp SMTPConfig, webhookTimeout time.Duration) *Dispatcher {
	return &Dispatcher{
		smtp:       smtp,
		httpClient: &http.Client{Timeout: webhookTimeout},
	}
}

type ruleActions struct {
	Emails   []string `json:"email"`
	Webhooks []string `json:"webhook"`
}

func (d *Dispatcher) Dispatch(ctx context.Context, rule models.AlertRule, event models.DetectionEvent) error {
	raw, err := json.Marshal(rule.Actions)
	if err != nil {
		return fmt.Errorf("marshal actions: %w", err)
	}
	var actions ruleActions
	if err := json.Unmarshal(raw, &actions); err != nil {
		return fmt.Errorf("parse actions: %w", err)
	}

	for _, email := range actions.Emails {
		if err := d.sendEmail(email, rule, event); err != nil {
			slog.Error("email alert failed", "rule", rule.Name, "to", email, "err", err)
		}
	}
	for _, wh := range actions.Webhooks {
		if err := d.sendWebhook(ctx, wh, rule, event); err != nil {
			slog.Error("webhook alert failed", "rule", rule.Name, "url", wh, "err", err)
		}
	}
	return nil
}

func (d *Dispatcher) sendEmail(to string, rule models.AlertRule, event models.DetectionEvent) error {
	if d.smtp.Host == "" {
		slog.Warn("SMTP not configured, skipping email", "to", to)
		return nil
	}
	body := fmt.Sprintf("Subject: [Sentinel AI] Alert: %s\r\n\r\n"+
		"Rule: %s\nCamera: %s\nSituations: %s\nTime: %s\n",
		rule.Name, rule.Name, event.CameraID,
		strings.Join(situationStrings(event.Situations), ", "),
		time.Unix(int64(event.Timestamp), 0).UTC().Format(time.RFC3339),
	)
	addr := fmt.Sprintf("%s:%d", d.smtp.Host, d.smtp.Port)
	auth := smtp.PlainAuth("", d.smtp.User, d.smtp.Pass, d.smtp.Host)
	return smtp.SendMail(addr, auth, d.smtp.From, []string{to}, []byte(body))
}

func (d *Dispatcher) sendWebhook(ctx context.Context, url string, rule models.AlertRule, event models.DetectionEvent) error {
	payload := map[string]any{
		"rule":       rule.Name,
		"camera_id":  event.CameraID,
		"event_id":   event.EventID,
		"situations": event.Situations,
		"timestamp":  event.Timestamp,
	}
	b, _ := json.Marshal(payload)
	req, err := http.NewRequestWithContext(ctx, http.MethodPost, url, bytes.NewReader(b))
	if err != nil {
		return err
	}
	req.Header.Set("Content-Type", "application/json")
	resp, err := d.httpClient.Do(req)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode >= 400 {
		return fmt.Errorf("webhook returned %d", resp.StatusCode)
	}
	return nil
}

func situationStrings(s []models.SituationLabel) []string {
	out := make([]string, len(s))
	for i, v := range s {
		out[i] = string(v)
	}
	return out
}
