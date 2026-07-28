package main

import (
	"context"
	"log/slog"
	"os"
	"os/signal"
	"sync"
	"syscall"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/db"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	"github.com/hanyaa/sentinel-ai/internal/ingestion"
)

type activeWorker struct {
	cancel context.CancelFunc
	status string
}

func main() {
	cfg := config.Load()

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	pool, err := db.NewPool(ctx, cfg.DatabaseURL, int32(cfg.DBMaxConns), int32(cfg.DBMinConns))
	if err != nil {
		slog.Error("db connect", "err", err)
		os.Exit(1)
	}
	defer pool.Close()

	cameraRepo := repository.NewCameraRepo(pool)

	conn, err := rabbitmq.NewConnection(cfg.RabbitMQURL, cfg.RabbitMQExchange)
	if err != nil {
		slog.Error("rabbitmq connect", "err", err)
		os.Exit(1)
	}
	defer conn.Close()

	pub := rabbitmq.NewPublisher(conn)

	workers := make(map[uuid.UUID]activeWorker)
	var mu sync.Mutex

	ticker := time.NewTicker(5 * time.Second)
	defer ticker.Stop()

	slog.Info("dynamic ingestion engine started, polling database...")

	for {
		select {
		case <-ctx.Done():
			// Gracefully stop all active ingestion loops
			mu.Lock()
			for id, w := range workers {
				w.cancel()
				delete(workers, id)
			}
			mu.Unlock()
			slog.Info("ingestion engine stopped gracefully")
			return
		case <-ticker.C:
			// Query the cameras table for current entries
			cams, err := cameraRepo.List(ctx)
			if err != nil {
				slog.Error("failed to query cameras list", "err", err)
				continue
			}

			mu.Lock()
			activeIDs := make(map[uuid.UUID]bool)

			for _, cam := range cams {
				// Only ingest cameras marked as active
				if cam.Status != "active" {
					if w, ok := workers[cam.ID]; ok {
						slog.Info("stopping ingestion: status changed", "camera", cam.Name, "status", cam.Status)
						w.cancel()
						delete(workers, cam.ID)
					}
					continue
				}

				activeIDs[cam.ID] = true

				// If not running, spawn a new worker goroutine
				if _, running := workers[cam.ID]; !running {
					slog.Info("spawning dynamic ingestion worker", "camera", cam.Name, "id", cam.ID)

					wCtx, wCancel := context.WithCancel(ctx)
					workers[cam.ID] = activeWorker{cancel: wCancel, status: cam.Status}

					go func(id uuid.UUID, url string) {
						w := ingestion.NewWorker(id.String(), url,
							cfg.FrameWidth, cfg.FrameHeight,
							cfg.JPEGQuality, cfg.FrameDescaleRatio, pub)
						if err := w.Run(wCtx); err != nil && wCtx.Err() == nil {
							slog.Error("ingestion worker error", "camera", id, "err", err)
						}
					}(cam.ID, cam.RTSPURL)
				}
			}

			// If a camera has been deleted from the database, terminate its worker
			for id, w := range workers {
				if !activeIDs[id] {
					slog.Info("stopping ingestion: camera deleted from database", "id", id)
					w.cancel()
					delete(workers, id)
				}
			}
			mu.Unlock()
		}
	}
}

// Simulation mode: generate synthetic frames without real cameras.
// if cfg.SimulationMode {
// 	slog.Info("simulation mode active",
// 		"cameras", cfg.SimCameraCount,
// 		"fps", cfg.SimFPS,
// 	)
// 	sim := ingestion.NewSimSource(cfg.SimCameraCount, cfg.SimFPS, pub)
// 	if err := sim.Run(ctx); err != nil && ctx.Err() == nil {
// 		slog.Error("sim source error", "err", err)
// 		os.Exit(1)
// 	}
// 	return
// }

// Real mode: load camera RTSP URLs from env.
// Format: "camID=rtsp://host/path,camID2=rtsp://host2/path2"
// In production, fetch from the cameras table in Postgres instead.
// 	rawURLs := strings.Split(os.Getenv("CAMERA_RTSP_URLS"), ",")

// 	var wg sync.WaitGroup
// 	started := 0
// 	for _, raw := range rawURLs {
// 		parts := strings.SplitN(strings.TrimSpace(raw), "=", 2)
// 		if len(parts) != 2 || parts[1] == "" {
// 			continue
// 		}
// 		cameraID, rtspURL := parts[0], parts[1]
// 		wg.Add(1)
// 		started++
// 		go func(id, url string) {
// 			defer wg.Done()
// 			w := ingestion.NewWorker(id, url,
// 				cfg.FrameWidth, cfg.FrameHeight,
// 				cfg.JPEGQuality, cfg.FrameDescaleRatio, pub)
// 			if err := w.Run(ctx); err != nil && ctx.Err() == nil {
// 				slog.Error("ingestion worker error", "camera", id, "err", err)
// 			}
// 		}(cameraID, rtspURL)
// 	}

// 	slog.Info("ingestion service started",
// 		"cameras", started,
// 		"descale_ratio", cfg.FrameDescaleRatio,
// 	)
// 	wg.Wait()
// }
