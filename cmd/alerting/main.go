package main

import (
	"context"
	"log/slog"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/hanyaa/sentinel-ai/internal/alerting"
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

	smtpCfg := alerting.SMTPConfig{
		Host: cfg.AlertSMTPHost,
		Port: cfg.AlertSMTPPort,
		User: cfg.AlertSMTPUser,
		Pass: cfg.AlertSMTPPass,
		From: cfg.AlertEmailFrom,
	}

	worker := alerting.NewWorker(
		rabbitmq.NewConsumer(conn),
		repository.NewAlertRepo(pool),
		alerting.NewEngine(),
		alerting.NewDispatcher(smtpCfg, time.Duration(cfg.AlertWebhookTimeoutSecs)*time.Second),
		cfg.RabbitMQEventsAlertQueue,
	)

	slog.Info("alerting service started")
	if err := worker.Run(ctx); err != nil && ctx.Err() == nil {
		slog.Error("alerting worker error", "err", err)
		os.Exit(1)
	}
}
