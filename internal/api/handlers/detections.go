package handlers

import (
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
)

type DetectionHandler struct {
	repo *repository.EventRepo
}

func NewDetectionHandler(repo *repository.EventRepo) *DetectionHandler {
	return &DetectionHandler{repo: repo}
}

// func (h *DetectionHandler) GetByEvent(w http.ResponseWriter, r *http.Request) {
// 	eventID := chi.URLParam(r, "id")
// 	detections, err := h.repo.GetDetectionsByEvent(r.Context(), eventID)
// 	if err != nil {
// 		http.Error(w, err.Error(), http.StatusInternalServerError)
// 		return
// 	}

// 	// Use standard library instead of the 'renderJSON' helper
// 	w.Header().Set("Content-Type", "application/json")
// 	if err := json.NewEncoder(w).Encode(detections); err != nil {
// 		http.Error(w, err.Error(), http.StatusInternalServerError)
// 		return
// 	}
// }
