package handlers

import (
	"encoding/json"
	"net/http"

	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

type AlertHandler struct {
	repo *repository.AlertRepo
}

func NewAlertHandler(repo *repository.AlertRepo) *AlertHandler {
	return &AlertHandler{repo: repo}
}

func (h *AlertHandler) ListRules(w http.ResponseWriter, r *http.Request) {
	rules, err := h.repo.ListRules(r.Context())
	if err != nil {
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	respond(w, map[string]any{"items": rules, "total": len(rules)})
}

func (h *AlertHandler) CreateRule(w http.ResponseWriter, r *http.Request) {
	var rule models.AlertRule
	if err := json.NewDecoder(r.Body).Decode(&rule); err != nil {
		http.Error(w, "bad request", http.StatusBadRequest)
		return
	}
	rule.Enabled = true
	if rule.MinConfidence == 0 {
		rule.MinConfidence = 0.6
	}
	if rule.CooldownSecs == 0 {
		rule.CooldownSecs = 300
	}
	if err := h.repo.CreateRule(r.Context(), &rule); err != nil {
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	w.WriteHeader(http.StatusCreated)
	respond(w, rule)
}
