package handlers

import (
	"encoding/json"
	"fmt"
	"log/slog"
	"net/http"
	"strconv"
	"strings"
	"time"

	"github.com/go-chi/chi/v5"
	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	minioclient "github.com/hanyaa/sentinel-ai/internal/storage/minio"
)

type EventHandler struct {
	repo        *repository.EventRepo
	minioClient *minioclient.Client
}

func NewEventHandler(repo *repository.EventRepo, minioClient *minioclient.Client) *EventHandler {
	return &EventHandler{
		repo:        repo,
		minioClient: minioClient, // Successfully passes the connection down
	}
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
		fmt.Printf("🔴 DATABASE LIST ERROR: %v\n", err)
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
	id, err := uuid.Parse(idStr)
	if err != nil {
		http.Error(w, "invalid id format", http.StatusBadRequest)
		return
	}

	// 1. Fetch the clip_key directly (Bypasses GetByID scan errors)
	clipKey, err := h.repo.GetClipKey(r.Context(), id)
	if err != nil {
		fmt.Printf("🔴 Clip Lookup Error for %s: %v\n", idStr, err)
		http.Error(w, "internal server error", http.StatusInternalServerError)
		return
	}

	if clipKey == "" {
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(map[string]string{
			"clip_url": "",
			"status":   "pending",
		})
		return
	}

	// 2. Convert s3://sentinel-clips/path/to/video.mp4
	// To: clips/path/to/video.mp4
	const prefix = "s3://sentinel-clips/"
	objectPath := strings.TrimPrefix(clipKey, prefix)

	// Generate the cryptographically signed S3 URL (Valid for 24 Hours)
	presignedURL, err := h.minioClient.PresignedURL(r.Context(), "sentinel-clips", objectPath)
	if err != nil {
		slog.Error("failed to generate secure presigned URL", "err", err)
		http.Error(w, "internal server error", http.StatusInternalServerError)
		return
	}

	// finalURL := presignedURL
	// if strings.Contains(finalURL, "//minio:9000") {
	// 	finalURL = strings.Replace(finalURL, "//minio:9000", "//localhost:9000", 1)
	// }

	// 4. Return JSON
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(map[string]string{"clip_url": presignedURL, "status": "available"})
}

func (h *EventHandler) ListVehicleSessions(w http.ResponseWriter, r *http.Request) {
	sessions, err := h.repo.ListVehicleSessions(r.Context())
	if err != nil {
		slog.Error("failed to retrieve vehicle sessions", "err", err)
		http.Error(w, "Failed to retrieve vehicle sessions", http.StatusInternalServerError)
		return
	}
	const prefix = "s3://sentinel-frames/"
	for i := range sessions {
		if sessions[i].EntryImage != nil && *sessions[i].EntryImage != "" {
			objectPath := strings.TrimPrefix(*sessions[i].EntryImage, prefix)
			presignedURL, err := h.minioClient.PresignedURL(r.Context(), "sentinel-frames", objectPath)
			if err == nil {
				sessions[i].EntryImage = &presignedURL
			} else {
				slog.Error("failed to presign entry image", "err", err, "path", objectPath)
			}
		}
		if sessions[i].ExitImage != nil && *sessions[i].ExitImage != "" {
			objectPath := strings.TrimPrefix(*sessions[i].ExitImage, prefix)
			presignedURL, err := h.minioClient.PresignedURL(r.Context(), "sentinel-frames", objectPath)
			if err == nil {
				sessions[i].ExitImage = &presignedURL
			} else {
				slog.Error("failed to presign exit image", "err", err, "path", objectPath)
			}
		}
	}
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(sessions)
}
