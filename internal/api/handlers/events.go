package handlers

import (
	"encoding/json"
	"fmt"
	"log/slog"
	"net/http"
	"strconv"
	"time"

	"github.com/go-chi/chi/v5"
	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
)

type EventHandler struct {
	repo *repository.EventRepo
}

func NewEventHandler(repo *repository.EventRepo) *EventHandler {
	return &EventHandler{repo: repo}
}

func (h *EventHandler) List(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()

	filter := repository.EventFilter{
		// Limit:  50,
		// Offset: 0,
	}
	if v := q.Get("limit"); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			filter.Limit = n
		}
	}
	if v := q.Get("offset"); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			filter.Offset = n
		}
	}
	if v := q.Get("camera_id"); v != "" {
		id, err := uuid.Parse(v)
		if err == nil {
			filter.CameraID = &id
		}
	}
	if v := q.Get("class_name"); v != "" {
		filter.ClassName = &v
	}
	if v := q.Get("status"); v != "" {
		filter.Status = &v
	}
	if v := q.Get("severity"); v != "" {
		filter.Severity = &v
	}
	if v := q.Get("since"); v != "" {
		if t, err := time.Parse(time.RFC3339, v); err == nil {
			filter.Since = &t
		}
	}

	events, err := h.repo.List(r.Context(), filter)
	if err != nil {
		fmt.Printf("DATABASE LIST ERROR: %v\n", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	respond(w, map[string]any{"items": events, "total": len(events)})
}

func (h *EventHandler) Acknowledge(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	if err := h.repo.UpdateStatus(r.Context(), id, "closed"); err != nil {
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	respond(w, map[string]string{"status": "closed"})
}

func (h *EventHandler) Resolve(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	if err := h.repo.UpdateStatus(r.Context(), id, "resolved"); err != nil {
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	respond(w, map[string]string{"status": "resolved"})
}

// GetStats serves the database counts to the dashboard
func (h *EventHandler) GetTotalCount(w http.ResponseWriter, r *http.Request) {
	stats, err := h.repo.GetStats(r.Context())
	if err != nil {
		slog.Error("failed to fetch database stats", "err", err)
		http.Error(w, "internal database error", http.StatusInternalServerError)
		return
	}

	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(stats)
}

// ListVehicleSessions serves the gate visits, newest first. Optional query parameters:
// since (RFC3339; visits with an entry or exit at or after it), status, plate (contains),
// limit (default 1000, max 5000) and offset. Invalid values are ignored like in List.
func (h *EventHandler) ListVehicleSessions(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	filter := repository.VehicleSessionFilter{}
	if v := q.Get("since"); v != "" {
		if t, err := time.Parse(time.RFC3339, v); err == nil {
			filter.Since = &t
		}
	}
	if v := q.Get("status"); v != "" {
		filter.Status = &v
	}
	if v := q.Get("plate"); v != "" {
		filter.Plate = &v
	}
	if v := q.Get("limit"); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			filter.Limit = n
		}
	}
	if v := q.Get("offset"); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			filter.Offset = n
		}
	}
	sessions, err := h.repo.ListVehicleSessions(r.Context(), filter)
	if err != nil {
		http.Error(w, "Failed to retrieve vehicle sessions", http.StatusInternalServerError)
		return
	}
	// Return the relative paths directly (e.g., /media/snapshots/...)
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(sessions)
}