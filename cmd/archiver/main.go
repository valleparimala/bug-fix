package main

import (
	"context"
	"log/slog"
	"os"
	"os/signal"
	"syscall"

	"github.com/hanyaa/sentinel-ai/internal/archiver"
	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/db"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"

	// minioclient "github.com/hanyaa/sentinel-ai/internal/storage/minio"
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

	// mc, err := minioclient.NewClient(
	// 	cfg.MinIOEndpoint, cfg.MinIOAccessKey, cfg.MinIOSecretKey,
	// 	cfg.MinIOBucketFrames, cfg.MinIOBucketClips,
	// 	cfg.MinIOUseSSL, cfg.ClipRetentionDays,
	// )
	// if err != nil {
	// 	slog.Error("minio connect", "err", err)
	// 	os.Exit(1)
	// }

	worker := archiver.NewWorker(
		rabbitmq.NewConsumer(conn),
		repository.NewEventRepo(pool),
		cfg.RabbitMQEventsArchiveQueue,
		rdb,
		cfg.MinEventFrames,
	)

	slog.Info("archiver service started")
	if err := worker.Run(ctx); err != nil && ctx.Err() == nil {
		slog.Error("archiver worker error", "err", err)
		os.Exit(1)
	}
}
