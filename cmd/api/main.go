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

	hub := websocket.NewHub()

	cameraRepo := repository.NewCameraRepo(pool)
	if n, err := cameraRepo.ClearAIStreams(ctx); err != nil {
		slog.Error("clear ai_rtsp_url", "err", err)
	} else if n > 0 {
		slog.Info("cleared ai_rtsp_url: the AI reads the main stream", "cameras", n)
	}
	eventRepo := repository.NewEventRepo(pool)

	router := api.NewRouter(
		handlers.NewCameraHandler(cameraRepo, conn),
		handlers.NewEventHandler(eventRepo),
		hub,
	)

	consumer := rabbitmq.NewConsumer(conn)
	srv := api.NewServer(":"+cfg.APIPort, router).
		WithEventConsumer(consumer, cfg.RabbitMQEventsAPIQueue, rabbitmq.RoutingKeyEvents, hub)

	if err := srv.Run(ctx); err != nil && ctx.Err() == nil {
		slog.Error("api server error", "err", err)
		os.Exit(1)
	}
}
