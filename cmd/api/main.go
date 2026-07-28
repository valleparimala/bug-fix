package main

import (
	"context"
	"log/slog"
	"os"
	"os/signal"
	"syscall"

	"github.com/hanyaa/sentinel-ai/internal/api"
	"github.com/hanyaa/sentinel-ai/internal/api/handlers"
	"github.com/hanyaa/sentinel-ai/internal/api/websocket"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/db"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	minioclient "github.com/hanyaa/sentinel-ai/internal/storage/minio" // IMPORT MINIO WRAPPER
)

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

	conn, err := rabbitmq.NewConnection(cfg.RabbitMQURL, cfg.RabbitMQExchange)
	if err != nil {
		slog.Error("rabbitmq connect", "err", err)
		os.Exit(1)
	}
	defer conn.Close()

	// ─── 1. INITIALIZE MINIO CLIENT CONNECTION FOR S3 ───
	mc, err := minioclient.NewClient(
		cfg.MinIOEndpoint, cfg.MinIOAccessKey, cfg.MinIOSecretKey,
		cfg.MinIOBucketFrames, cfg.MinIOBucketClips,
		cfg.MinIOUseSSL, cfg.ClipRetentionDays,
	)
	if err != nil {
		slog.Error("minio connect", "err", err)
		os.Exit(1)
	}
	// ────────────────────────────────────────────────────

	hub := websocket.NewHub()

	cameraRepo := repository.NewCameraRepo(pool)
	eventRepo := repository.NewEventRepo(pool)
	alertRepo := repository.NewAlertRepo(pool)

	settingsPub := rabbitmq.NewPublisher(conn)
	settingsRepo := repository.NewSettingsRepo(pool)

	router := api.NewRouter(
		handlers.NewCameraHandler(cameraRepo, conn),
		handlers.NewEventHandler(eventRepo, mc), // ─── 2. PASSED MC AS THE SECOND ARGUMENT HERE ───
		handlers.NewAlertHandler(alertRepo),
		handlers.NewSettingsHandler(settingsRepo, settingsPub),
		hub,
		cfg.JWTSecret,
	)

	consumer := rabbitmq.NewConsumer(conn)
	srv := api.NewServer(":"+cfg.APIPort, router).
		WithEventConsumer(consumer, cfg.RabbitMQEventsAPIQueue, rabbitmq.RoutingKeyEvents, hub)

	if err := srv.Run(ctx); err != nil && ctx.Err() == nil {
		slog.Error("api server error", "err", err)
		os.Exit(1)
	}
}
