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
	// into a direct link the browser can play from Port 9000.
	// for i := range events {
	// 	if events[i].ClipPath != nil && *events[i].ClipPath != "" {
	// 		s3Path := *events[i].ClipPath
	// 		const prefix = "s3://sentinel-clips/"
	// 		objectPath := strings.TrimPrefix(s3Path, prefix)
	// 		// 2. Construct the direct MinIO access URL
	// 		// This transforms s3://sentinel-clips/clips/... into http://localhost:9000/sentinel-clips/clips/...
	// 		directURL := fmt.Sprintf("http://localhost:9000/sentinel-clips/%s", objectPath)
	// 		events[i].ClipPath = &directURL
	// 	}
	// }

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

func (h *EventHandler) GetClipURL(w http.ResponseWriter, r *http.Request) {
	idStr := chi.URLParam(r, "id")
	if _, err := uuid.Parse(idStr); err != nil {
		http.Error(w, "invalid id format", http.StatusBadRequest)
		return
	}

	// Return a safe, empty payload so the React UI doesn't crash or hang
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(map[string]string{
		"clip_url": "",
		"status":   "unavailable_local_mode",
	})
}

func (h *EventHandler) ListVehicleSessions(w http.ResponseWriter, r *http.Request) {
	sessions, err := h.repo.ListVehicleSessions(r.Context())
	if err != nil {
		http.Error(w, "Failed to retrieve vehicle sessions", http.StatusInternalServerError)
		return
	}
	// Return the relative paths directly (e.g., /media/snapshots/...)
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(sessions)
}