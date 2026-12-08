package main

import (
	"context"
	"log/slog"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/hanyaa/sentinel-ai/internal/archiver"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/db"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"

	"github.com/redis/go-redis/v9"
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

	redisAddr := os.Getenv("REDIS_URL")
	if redisAddr == "" {
		redisAddr = "redis:6379"
	}

	rdb := redis.NewClient(&redis.Options{
		Addr: redisAddr, // Will connect to your docker service
	})
	if err := rdb.Ping(ctx).Err(); err != nil {
		slog.Error("redis connect", "err", err)
		os.Exit(1)
	}
	defer rdb.Close()

	// One open visit per plate: without the database rule an entry insert cannot run, so a failure here
	// stops the archiver (Docker restarts it) instead of silently recording duplicates.
	eventRepo := repository.NewEventRepo(pool)
	duplicates, err := eventRepo.EnsureOneOpenVisit(ctx)
	if err != nil {
		slog.Error("vehicle sessions: one open visit per plate", "err", err)
		os.Exit(1)
	}
	slog.Info("vehicle sessions: one open visit per plate enforced", "duplicates_marked", duplicates)
	if err := eventRepo.EnsureGateColumns(ctx); err != nil {
		slog.Error("vehicle sessions: gate columns", "err", err)
		os.Exit(1)
	}

	worker := archiver.NewWorker(
		rabbitmq.NewConsumer(conn),
		eventRepo,
		cfg.RabbitMQEventsArchiveQueue,
		rdb,
		cfg.MinEventFrames,
		time.Duration(cfg.SessionIdleSeconds)*time.Second,
	)

	slog.Info("archiver service started")
	if err := worker.Run(ctx); err != nil && ctx.Err() == nil {
		slog.Error("archiver worker error", "err", err)
		os.Exit(1)
	}
}
