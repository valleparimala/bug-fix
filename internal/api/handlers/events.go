package handlers

import (
	"encoding/json"
	"errors"
	"fmt"
	"log/slog"
	"net/http"
	"strconv"
	"strings"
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
	filter.Unread = q.Get("unread") == "true"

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

// Review queue bodies: the operator name comes from the wallboard's Settings (no authentication
// exists yet, so it is a label, not an identity), but it is required: every record an operator
// touches says who touched it, and an anonymous action is refused rather than filed as "operator".
type reviewBody struct {
	Plate    string `json:"plate"`
	Operator string `json:"operator"`
	Reason   string `json:"reason"` // dismiss only: why the track needs no plate
}

// Dismiss reasons the wallboard offers; stored on the track as review_reason.
const (
	dismissNotAVehicle   = "not_a_vehicle"  // nothing to identify in the picture
	dismissAlreadyLogged = "already_logged" // the same vehicle is already in the log (a second track of one pass)
)

func readReviewBody(w http.ResponseWriter, r *http.Request) (reviewBody, bool) {
	var b reviewBody
	if err := json.NewDecoder(r.Body).Decode(&b); err != nil {
		http.Error(w, "invalid body", http.StatusBadRequest)
		return b, false
	}
	b.Operator = strings.TrimSpace(b.Operator)
	if b.Operator == "" {
		http.Error(w, "operator name required", http.StatusBadRequest)
		return b, false
	}
	switch b.Reason = strings.TrimSpace(b.Reason); b.Reason {
	case "":
		b.Reason = dismissNotAVehicle
	case dismissNotAVehicle, dismissAlreadyLogged:
	default:
		http.Error(w, "unknown reason", http.StatusBadRequest)
		return b, false
	}
	return b, true
}

func reviewError(w http.ResponseWriter, err error) {
	switch {
	case errors.Is(err, repository.ErrNotFound):
		http.Error(w, "not found", http.StatusNotFound)
	case errors.Is(err, repository.ErrInvalidPlate):
		http.Error(w, "not an Indian plate", http.StatusBadRequest)
	default:
		slog.Error("review action failed", "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
	}
}

// Identify records the plate an operator read off an unread track's snapshot.
func (h *EventHandler) Identify(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	b, ok := readReviewBody(w, r)
	if !ok {
		return
	}
	visit, err := h.repo.IdentifyEvent(r.Context(), id, b.Plate, b.Operator)
	if err != nil {
		reviewError(w, err)
		return
	}
	respond(w, map[string]any{"status": "identified", "vehicle_session_id": visit})
}

// Dismiss takes a track out of the review queue without a plate.
func (h *EventHandler) Dismiss(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	b, ok := readReviewBody(w, r)
	if !ok {
		return
	}
	if err := h.repo.DismissEvent(r.Context(), id, b.Operator, b.Reason); err != nil {
		reviewError(w, err)
		return
	}
	respond(w, map[string]string{"status": "dismissed"})
}

// AcknowledgeVehicleSession marks a prolonged or orphan visit as reviewed.
func (h *EventHandler) AcknowledgeVehicleSession(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	b, ok := readReviewBody(w, r)
	if !ok {
		return
	}
	if err := h.repo.AcknowledgeVehicleSession(r.Context(), id, b.Operator); err != nil {
		reviewError(w, err)
		return
	}
	respond(w, map[string]string{"status": "reviewed"})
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