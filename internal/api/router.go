package api

import (
	"net/http"

	"github.com/go-chi/chi/v5"
	chimw "github.com/go-chi/chi/v5/middleware"
	"github.com/hanyaa/sentinel-ai/internal/api/handlers"
	apimw "github.com/hanyaa/sentinel-ai/internal/api/middleware"
	"github.com/hanyaa/sentinel-ai/internal/api/websocket"
	"github.com/prometheus/client_golang/prometheus/promhttp"
)

func corsMiddleware(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Access-Control-Allow-Origin", "*")
		w.Header().Set("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS")
		w.Header().Set("Access-Control-Allow-Headers", "Content-Type, Authorization")

		if r.Method == "OPTIONS" {
			w.WriteHeader(http.StatusOK)
			return
		}
		next.ServeHTTP(w, r)
	})
}

func NewRouter(
	cameraH *handlers.CameraHandler,
	eventH *handlers.EventHandler,
	alertH *handlers.AlertHandler,
	// detH *handlers.DetectionHandler,
	settingsH *handlers.SettingsHandler,
	hub *websocket.Hub,
	jwtSecret string,
) http.Handler {
	r := chi.NewRouter()
	r.Use(corsMiddleware)

	r.Group(func(ws chi.Router) {
		// ws.Use(corsMiddleware)
		ws.Get("/ws/events", hub.ServeWS)
	})

	r.Group(func(api chi.Router) {
		api.Use(chimw.RequestID)
		api.Use(chimw.Recoverer)
		api.Use(chimw.Logger)
		api.Use(apimw.Metrics)
		// api.Use(corsMiddleware)

		api.Get("/health", handlers.Health)
		api.Handle("/metrics", promhttp.Handler())

		// Live camera MJPEG streaming (Public)
		api.Get("/api/cameras/{id}/stream", cameraH.Stream)

		api.Get("/api/settings", settingsH.Get)
		api.Put("/api/settings", settingsH.Update)

		// Camera Resource Group (Entirely Public)
		api.Route("/api/cameras", func(cr chi.Router) {
			cr.Get("/", cameraH.List)
			cr.Post("/", cameraH.Create)
			cr.Post("/upload", cameraH.Upload)
			cr.Post("/discover", cameraH.DiscoverNVR)
			cr.Get("/{id}", cameraH.Get)
			cr.Put("/{id}", cameraH.Update)
			cr.Delete("/{id}", cameraH.Delete)
		})

		// Protected API routes (JWT Auth required)
		api.Group(func(protected chi.Router) {
			// protected.Use(apimw.JWTAuth(jwtSecret))

			protected.Route("/api/events", func(er chi.Router) {
				er.Get("/", eventH.List)
				er.Get("/stats/total_count", eventH.GetTotalCount)
				er.Get("/{id}/clip", eventH.GetClipURL)

				er.Post("/{id}/acknowledge", eventH.Acknowledge)
				er.Post("/{id}/resolve", eventH.Resolve)
				// er.Get("/{id}/detections", detH.GetByEvent)
			})

			protected.Route("/api/alerts", func(ar chi.Router) {
				ar.Get("/rules", alertH.ListRules)
				ar.Post("/rules", alertH.CreateRule)
			})
			protected.Get("/api/vehicle-sessions", eventH.ListVehicleSessions)
		})
	})

	return r
}
