package handlers

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"github.com/go-chi/chi/v5"
	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	"github.com/hanyaa/sentinel-ai/internal/models"
	amqp "github.com/rabbitmq/amqp091-go"
	// "github.com/use-go/onvif"
	// "github.com/use-go/onvif/media"
)

type CameraHandler struct {
	repo *repository.CameraRepo
	conn *rabbitmq.Connection
}

func NewCameraHandler(repo *repository.CameraRepo, conn *rabbitmq.Connection) *CameraHandler {
	return &CameraHandler{
		repo: repo,
		conn: conn,
	}
}

func (h *CameraHandler) DiscoverNVR(w http.ResponseWriter, r *http.Request) {
	var req struct {
		IPAddress string `json:"ip_address"` // host or host:port
		Port      int    `json:"port"`       // ONVIF port when not in ip_address; 0 means 80
		Username  string `json:"username"`
		Password  string `json:"password"`
	}

	w.Header().Set("Content-Type", "application/json")

	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		w.WriteHeader(http.StatusBadRequest)
		json.NewEncoder(w).Encode(map[string]string{"error": "Invalid request body"})
		return
	}
	// 1. Clean Inputs
	req.IPAddress = strings.TrimSpace(req.IPAddress)
	req.Username = strings.TrimSpace(req.Username)
	req.Password = strings.TrimSpace(req.Password)
	// No default credentials: a device never has them, and a blank field would reach it as a
	// made-up login and come back as "wrong password" for the wrong reason.
	if req.Username == "" || req.Password == "" {
		w.WriteHeader(http.StatusBadRequest)
		json.NewEncoder(w).Encode(map[string]string{"error": "ONVIF username and password are required."})
		return
	}

	// The ONVIF port is whatever the device uses (80 on most NVRs, 8899 on generic OEM cameras);
	// the operator gives it as host:port or in the port field, and 80 is only the fallback.
	host, port, err := parseONVIFEndpoint(req.IPAddress, req.Port)
	if err != nil {
		w.WriteHeader(http.StatusBadRequest)
		json.NewEncoder(w).Encode(map[string]string{"error": err.Error()})
		return
	}
	endpoint := net.JoinHostPort(host, strconv.Itoa(port))

	// Either ONVIF call can fail for the same three reasons (nothing answers, wrong credentials, not
	// ONVIF); discoverFailure tells them apart so the operator fixes the right thing.
	fail := func(step string, err error) {
		status, msg := discoverFailure(endpoint, err)
		slog.Warn("nvr discovery failed", "host", endpoint, "step", step, "status", status, "err", err)
		w.WriteHeader(status)
		json.NewEncoder(w).Encode(map[string]string{"error": msg})
	}

	//  Fetch NVR Hardware Metadata (The System Card) ───
	deviceInfo, err := onvifGetDeviceInfo(endpoint, req.Username, req.Password)
	if err != nil {
		fail("device_info", err)
		return
	}

	// ─── Fetch Profiles from ONVIF ───
	// The media service path differs per vendor; the device says where it is (default /onvif/media).
	mediaURL := onvifMediaURL(endpoint, req.Username, req.Password)
	profiles, err := onvifGetProfiles(mediaURL, req.Username, req.Password)
	if err != nil {
		fail("profiles", err)
		return
	}

	//  Pre-load Existing Cameras to Prevent Database Duplicates ───
	// Without this list every channel would be registered again, so a failure to read it is a failure.
	existingCams, err := h.repo.List(r.Context())
	if err != nil {
		slog.Error("nvr discovery: list cameras", "host", endpoint, "err", err)
		w.WriteHeader(http.StatusInternalServerError)
		json.NewEncoder(w).Encode(map[string]string{"error": "Could not read the registered cameras; try again."})
		return
	}
	existing := existingByStream(existingCams)

	var registered []models.Camera
	var duplicates, updated, skipped []string

	// ─── Collect every stream the NVR offers ───
	var candidates []streamCandidate
	for _, profile := range profiles {
		rawURL, err := onvifGetStreamUri(mediaURL, req.Username, req.Password, profile.Token)
		if err != nil || rawURL == "" {
			// Told, not hidden: the operator otherwise sees 3 of 4 channels and no reason.
			label := profile.Name
			if label == "" {
				label = profile.Token
			}
			slog.Warn("nvr discovery: no stream URI for profile", "host", endpoint, "profile", label, "err", err)
			skipped = append(skipped, label)
			continue
		}
		if strings.HasPrefix(rawURL, "rtsp://") && !strings.Contains(rawURL, "@") {
			rawURL = strings.Replace(rawURL, "rtsp://", fmt.Sprintf("rtsp://%s:%s@", req.Username, req.Password), 1)
		}
		candidates = append(candidates, streamCandidate{URL: rawURL, Name: profile.Name, Width: profile.Width, Height: profile.Height})
	}

	// ─── One camera per channel, on its main stream (the edge reads it for the AI and the live view) ───
	for _, pair := range pairStreams(candidates) {
		// Already registered: keep it, or refresh its credentials when the device's password changed
		// (same stream, other account) so the row the operator switched on keeps working.
		switch action, cam := planStream(existing, pair.Main); action {
		case keepStream:
			duplicates = append(duplicates, pair.Name)
			continue
		case refreshCredentials:
			cam.RTSPURL = pair.Main
			if err := h.repo.Update(r.Context(), cam); err != nil {
				slog.Warn("nvr discovery: refresh credentials", "host", endpoint, "camera", cam.Name, "err", err)
				skipped = append(skipped, cam.Name)
			} else {
				updated = append(updated, cam.Name)
			}
			continue
		}

		// Clean the camera name (The Pretty Name Filter)
		camName := pair.Name
		if camName == "" || strings.Contains(camName, "MediaProfile") || strings.Contains(camName, "MainStream") || strings.Contains(camName, "SubStream") {
			camName = fmt.Sprintf("Camera %s", pair.Channel)
		}

		// Registered switched off: an NVR may offer 60 channels and the edge cannot analyse them
		// all. The operator switches on the ones that matter (PUT status), up to MAX_ACTIVE_CAMERAS.
		cam := models.Camera{
			Name:      camName,
			RTSPURL:   pair.Main,
			Location:  host,
			Status:    repository.CameraInactive,
			FPSTarget: 5,
		}

		// Save to PostgreSQL
		if err := h.repo.Create(r.Context(), &cam); err == nil {
			registered = append(registered, cam)
		}
	}

	// ─── Send Rich Response back to React UI ───
	var hardwareMap map[string]string
	if deviceInfo != nil {
		hardwareMap = map[string]string{
			"manufacturer":  deviceInfo.Manufacturer,
			"model":         deviceInfo.Model,
			"firmware":      deviceInfo.FirmwareVersion,
			"serial_number": deviceInfo.SerialNumber,
		}
	}

	json.NewEncoder(w).Encode(map[string]any{
		"success":       true,
		"cameras_found": len(registered),
		"items":         registered,
		"duplicates":    duplicates,
		"updated":       updated, // registered cameras whose credentials were refreshed
		"skipped":       skipped, // profiles with no stream URI, or rows that could not be updated
		"hardware":      hardwareMap,
		"max_active":    h.repo.ActiveLimit(),
	})
}

// List returns every camera, on or off (the edge keeps the active ones), with the limit on active
// cameras so the dashboard can show "2 of 4 monitored".
func (h *CameraHandler) List(w http.ResponseWriter, r *http.Request) {
	cams, err := h.repo.List(r.Context())
	if err != nil {
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	active := 0
	for _, c := range cams {
		if c.Status == repository.CameraActive {
			active++
		}
	}
	respond(w, map[string]any{"items": cams, "total": len(cams), "active": active, "max_active": h.repo.ActiveLimit()})
}

// limitReached refuses switching on one more camera, with the limit so the dashboard can say why.
func (h *CameraHandler) limitReached(w http.ResponseWriter) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(http.StatusConflict)
	json.NewEncoder(w).Encode(map[string]any{
		"error":      fmt.Sprintf("At most %d cameras can be monitored. Switch one off first.", h.repo.ActiveLimit()),
		"max_active": h.repo.ActiveLimit(),
	})
}

// cameraStatusError is the answer to a camera request with an unknown status.
const cameraStatusError = "status must be active or inactive"

// normalizeCameraStatus returns the stored form of a requested status ("active" or "inactive", any
// case and surrounding spaces accepted) and whether it is one of them.
func normalizeCameraStatus(status string) (string, bool) {
	switch s := strings.ToLower(strings.TrimSpace(status)); s {
	case repository.CameraActive, repository.CameraInactive:
		return s, true
	default:
		return "", false
	}
}

func (h *CameraHandler) Get(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	cam, err := h.repo.Get(r.Context(), id)
	if err != nil {
		http.Error(w, "not found", http.StatusNotFound)
		return
	}
	respond(w, cam)
}

func (h *CameraHandler) Create(w http.ResponseWriter, r *http.Request) {
	var cam models.Camera
	if err := json.NewDecoder(r.Body).Decode(&cam); err != nil {
		http.Error(w, "bad request", http.StatusBadRequest)
		return
	}
	// A camera added by hand is switched on unless the request says otherwise, within the limit.
	if cam.Status == "" {
		cam.Status = repository.CameraActive
	}
	status, ok := normalizeCameraStatus(cam.Status)
	if !ok {
		http.Error(w, cameraStatusError, http.StatusBadRequest)
		return
	}
	cam.Status = status
	cam.AIRTSPURL = "" // the AI always reads the main stream (rtsp_url)
	if cam.FPSTarget == 0 {
		cam.FPSTarget = 5
	}

	if cam.GateRole == "" {
		cam.GateRole = "general"
	}
	role, ok := normalizeGateRole(cam.GateRole)
	if !ok {
		http.Error(w, gateRoleError, http.StatusBadRequest)
		return
	}
	cam.GateRole = role
	if err := h.repo.Create(r.Context(), &cam); err != nil {
		if errors.Is(err, repository.ErrActiveLimit) {
			h.limitReached(w)
			return
		}
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	w.WriteHeader(http.StatusCreated)
	respond(w, cam)
}

// Allows React UI to update the camera's Gate Role
func (h *CameraHandler) Update(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}
	// Decode the incoming updates
	var updates models.Camera
	if err := json.NewDecoder(r.Body).Decode(&updates); err != nil {
		http.Error(w, "bad request", http.StatusBadRequest)
		return
	}
	// Fetch the existing camera so we don't accidentally overwrite data
	existingCam, err := h.repo.Get(r.Context(), id)
	if err != nil {
		http.Error(w, "camera not found", http.StatusNotFound)
		return
	}

	// Apply updates from the UI
	if updates.Name != "" {
		existingCam.Name = updates.Name
	}
	if updates.GateRole != "" {
		role, ok := normalizeGateRole(updates.GateRole)
		if !ok {
			http.Error(w, gateRoleError, http.StatusBadRequest)
			return
		}
		existingCam.GateRole = role
	}
	// Switching on or off first: a refused switch-on (limit reached) leaves the camera untouched.
	if updates.Status != "" {
		status, ok := normalizeCameraStatus(updates.Status)
		if !ok {
			http.Error(w, cameraStatusError, http.StatusBadRequest)
			return
		}
		if err := h.repo.SetActive(r.Context(), id, status == repository.CameraActive); err != nil {
			switch {
			case errors.Is(err, repository.ErrActiveLimit):
				h.limitReached(w)
			case errors.Is(err, repository.ErrCameraNotFound):
				http.Error(w, "camera not found", http.StatusNotFound)
			default:
				slog.Error("failed to switch camera", "id", id, "status", status, "err", err)
				http.Error(w, "internal error", http.StatusInternalServerError)
			}
			return
		}
		existingCam.Status = status
		slog.Info("camera switched", "id", id, "name", existingCam.Name, "status", status)
	}
	// Save changes using the repo.Update method
	if err := h.repo.Update(r.Context(), existingCam); err != nil {
		slog.Error("failed to update camera", "id", id, "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	respond(w, existingCam)
}

func (h *CameraHandler) Delete(w http.ResponseWriter, r *http.Request) {
	id, err := uuid.Parse(chi.URLParam(r, "id"))
	if err != nil {
		http.Error(w, "invalid id", http.StatusBadRequest)
		return
	}

	cam, err := h.repo.Get(r.Context(), id)
	if err != nil {
		// If camera is already gone, return success silently
		w.WriteHeader(http.StatusNoContent)
		return
	}

	if err := h.repo.SoftDelete(r.Context(), id); err != nil {
		slog.Error("failed to soft delete camera from database", "id", id, "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}

	// The source file under /videos is never removed: it may be the only copy.
	_ = cam

	// if err := h.repo.Delete(r.Context(), id); err != nil {
	// 	http.Error(w, "internal error", http.StatusInternalServerError)
	// 	return
	// }
	w.WriteHeader(http.StatusNoContent)
}

// streamQueueDepth is how many live-view pictures a viewer's queue holds before the oldest is dropped.
const streamQueueDepth = 3

// Stream consumes frames from RabbitMQ and streams them to the HTTP response as MJPEG.
func (h *CameraHandler) Stream(w http.ResponseWriter, r *http.Request) {
	cameraIDStr := chi.URLParam(r, "id")

	// 1. Open a channel to RabbitMQ
	ch, err := h.conn.Channel()
	if err != nil {
		slog.Error("failed to open rabbitmq channel for stream", "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	defer ch.Close()

	// 2. Declare a temporary, exclusive queue that auto-deletes when client disconnects. It keeps only
	// the newest few pictures: a slow browser then skips frames instead of falling further behind.
	queueName := fmt.Sprintf("stream-%s-%s", cameraIDStr, uuid.New().String()[:8])
	q, err := ch.QueueDeclare(
		queueName,
		false, // durable
		true,  // auto-delete when unused
		true,  // exclusive (only this connection can read)
		false, // no-wait
		amqp.Table{"x-max-length": streamQueueDepth, "x-overflow": "drop-head"},
	)
	if err != nil {
		slog.Error("failed to declare temporary stream queue", "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}

	// 3. Bind our temporary queue to the full frames exchange
	err = ch.QueueBind(
		q.Name,
		"frames.full."+cameraIDStr,
		"sentinel", // Exchange name
		false,
		nil,
	)
	if err != nil {
		slog.Error("failed to bind temporary stream queue", "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}

	// 4. Consume frames
	deliveries, err := ch.Consume(
		q.Name,
		"",    // consumer tag
		true,  // auto-ack
		true,  // exclusive
		false, // no-local
		false, // no-wait
		nil,
	)
	if err != nil {
		slog.Error("failed to start consuming", "err", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}

	// 5. Configure multipart HTTP MJPEG headers
	w.Header().Set("Content-Type", "multipart/x-mixed-replace; boundary=frame")
	w.Header().Set("Cache-Control", "no-cache, private")
	w.Header().Set("Pragma", "no-cache")
	w.Header().Set("Connection", "close")

	w.WriteHeader(http.StatusOK)
	if flusher, ok := w.(http.Flusher); ok {
		flusher.Flush()
	}

	slog.Info("client connected to live camera stream", "camera", cameraIDStr)

	const frameTimeout = 5 * time.Second
	timer := time.NewTimer(frameTimeout)
	defer timer.Stop()

	// 6. Write stream loop
	for {
		select {
		case <-r.Context().Done():
			slog.Info("client disconnected from camera stream", "camera", cameraIDStr)
			return

		case <-timer.C:
			slog.Warn("no frames received within timeout, closing stream", "camera", cameraIDStr)
			return

		case d, ok := <-deliveries:
			if !ok {
				slog.Warn("stream queue channel closed", "camera", cameraIDStr)
				return
			}

			// A frame arrived! Safely reset the 5-second countdown timer.
			if !timer.Stop() {
				select {
				case <-timer.C:
				default:
				}
			}
			timer.Reset(frameTimeout)

			var msg models.FrameMessage
			if err := json.Unmarshal(d.Body, &msg); err != nil {
				continue
			}

			// Write JPEG boundary header
			_, err = fmt.Fprintf(w, "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n", len(msg.FrameData))
			if err != nil {
				return
			}

			// Write raw frame bytes
			_, err = w.Write(msg.FrameData)
			if err != nil {
				return
			}

			// Write end boundary line
			_, err = w.Write([]byte("\r\n"))
			if err != nil {
				return
			}

			// Flush stream immediately down TCP socket
			if flusher, ok := w.(http.Flusher); ok {
				flusher.Flush()
			}
		}
	}
}

func (h *CameraHandler) Upload(w http.ResponseWriter, r *http.Request) {
	// 1. Parse Multipart Form (200MB limit)
	err := r.ParseMultipartForm(200 << 20)
	if err != nil {
		http.Error(w, "files too large or invalid payload", http.StatusBadRequest)
		return
	}

	files := r.MultipartForm.File["videos"]
	if len(files) == 0 {
		http.Error(w, "no video files found under form key 'videos'", http.StatusBadRequest)
		return
	}

	// 2. Ensure shared directory exists
	const uploadDir = "/videos"
	if err := os.MkdirAll(uploadDir, os.ModePerm); err != nil {
		slog.Error("failed to create upload target folder", "err", err)
		http.Error(w, "internal server error", http.StatusInternalServerError)
		return
	}

	var registered []models.Camera

	// 3. Process each video file
	for _, header := range files {
		src, err := header.Open()
		if err != nil {
			slog.Error("failed to read form file", "file", header.Filename, "err", err)
			continue
		}
		defer src.Close()

		filename := filepath.Base(header.Filename)
		uniqueFilename := uuid.New().String() + "_" + filename
		dstPath := filepath.Join(uploadDir, uniqueFilename)

		dst, err := os.Create(dstPath)
		if err != nil {
			slog.Error("failed to create destination file", "path", dstPath, "err", err)
			continue
		}
		defer dst.Close()

		if _, err := io.Copy(dst, src); err != nil {
			slog.Error("failed saving file bytes to disk", "path", dstPath, "err", err)
			continue
		}

		// 4. Create dynamic active camera record in database
		camName := strings.TrimSuffix(filename, filepath.Ext(filename))
		cam := models.Camera{
			Name:      camName,
			RTSPURL:   dstPath, // "/videos/my_video.mp4"
			Location:  "Uploaded Assets",
			Status:    "active", // Mark as 'active' so Ingestion pulls it
			FPSTarget: 5,
		}

		err = h.repo.Create(r.Context(), &cam)
		if errors.Is(err, repository.ErrActiveLimit) {
			// Over the limit: kept, switched off, for the operator to swap in.
			cam.Status = repository.CameraInactive
			err = h.repo.Create(r.Context(), &cam)
		}
		if err != nil {
			slog.Error("failed to insert camera into DB", "name", camName, "err", err)
			continue
		}

		registered = append(registered, cam)
		slog.Info("dynamically registered camera in database", "id", cam.ID, "name", camName, "file", dstPath)
	}

	activeCount := 0
	inactiveCount := 0

	for _, cam := range registered {
		if cam.Status == repository.CameraActive {
			activeCount++
		} else {
			inactiveCount++
		}
	}

	failedCount := len(files) - len(registered)

	message := "Videos registered successfully"

	if inactiveCount > 0 {
		message = "Camera limit reached. Some videos are inactive."
	}

	if failedCount > 0 {
		message += " Some uploads failed."
	}

	if len(registered) == 0 {
		message = "No videos registered successfully"
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(http.StatusInternalServerError)
	}

	respond(w, map[string]any{
		"success":        failedCount == 0,
		"message":        message,
		"items":          registered,
		"count":          len(registered),
		"active_count":   activeCount,
		"inactive_count": inactiveCount,
		"failed_count":   failedCount,
		"max_active":     h.repo.ActiveLimit(),
	})
}

func respond(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(v)
}
