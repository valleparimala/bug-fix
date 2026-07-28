package handlers

import (
	"encoding/json"
	"log/slog"
	"net/http"

	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
)

type SettingsHandler struct {
	repo *repository.SettingsRepo // Reference the settings repository instead of raw pgxpool
	pub  *rabbitmq.Publisher
}

func NewSettingsHandler(repo *repository.SettingsRepo, pub *rabbitmq.Publisher) *SettingsHandler {
	return &SettingsHandler{
		repo: repo,
		pub:  pub,
	}
}

func (h *SettingsHandler) Get(w http.ResponseWriter, r *http.Request) {
	configData, err := h.repo.Get(r.Context())
	if err != nil {
		// Fallback to hardcoded defaults if DB is temporarily unreachable
		w.Header().Set("Content-Type", "application/json")
		w.Write([]byte(`{"CONF_BASE": 0.5, "CONF_PPE": 0.4, "CONF_FIRESMOKE": 0.35, "CONF_FIGHT": 0.5, "NUM_PEOPLE_CROWD": 5}`))
		return
	}

	w.Header().Set("Content-Type", "application/json")
	w.Write(configData)
}

func (h *SettingsHandler) Update(w http.ResponseWriter, r *http.Request) {
	var newConfig map[string]interface{}
	if err := json.NewDecoder(r.Body).Decode(&newConfig); err != nil {
		http.Error(w, `{"error":"invalid json"}`, http.StatusBadRequest)
		return
	}

	configJSON, _ := json.Marshal(newConfig)
	if err := h.repo.Update(r.Context(), configJSON); err != nil {
		http.Error(w, `{"error":"failed to update settings"}`, http.StatusInternalServerError)
		return
	}

	if err := h.pub.Publish(r.Context(), rabbitmq.RoutingKeySettingsUpdate, newConfig); err != nil {
		slog.Error("failed to publish settings update over RabbitMQ", "err", err)
		// Not failing the HTTP request if the RabbitMQ broadcast fails
	} else {
		slog.Info("dynamically broadcasted new system settings over RabbitMQ")
	}

	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(map[string]string{"status": "success"})
}
