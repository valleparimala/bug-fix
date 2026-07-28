package main

import (
	"context"
	"log/slog"
	"os"
	"os/signal"
	"syscall"

	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/inference"
)

func main() {
	cfg := config.Load()

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	conn, err := rabbitmq.NewConnection(cfg.RabbitMQURL, cfg.RabbitMQExchange)
	if err != nil {
		slog.Error("rabbitmq connect", "err", err)
		os.Exit(1)
	}
	defer conn.Close()

	// Select detector based on mode.
	// Simulation: SimDetector generates realistic varied detections seeded by camera zone.
	// Production: swap in a real YOLO/TensorRT binding (see CLAUDE.md for instructions).
	var detector inference.Detector
	// if cfg.SimulationMode {
	// 	slog.Info("simulation mode active",
	// 		"event_rate", cfg.SimEventRate,
	// 	)
	// 	detector = inference.NewSimDetector(cfg.SimEventRate)
	// } else {
	// 	// TODO: replace with inference.NewYOLODetector(cfg.ModelPath, cfg.InferenceDevice)
	// 	slog.Warn("using StubDetector — no detections will be produced; set SIMULATION_MODE=true or provide a real detector")
	// 	detector = &inference.StubDetector{}
	// }

	classifier := inference.NewClassifier(inference.DefaultRules())
	consumer := rabbitmq.NewConsumer(conn)
	publisher := rabbitmq.NewPublisher(conn)

	worker := inference.NewWorker(detector, classifier, consumer, publisher, inference.WorkerConfig{
		Exchange:         cfg.RabbitMQExchange,
		FramesQueue:      cfg.RabbitMQFramesQueue,
		EventsRoutingKey: rabbitmq.RoutingKeyEvents,
		Prefetch:         cfg.BatchSize,
	})

	slog.Info("inference service started",
		"device", cfg.InferenceDevice,
		"model", cfg.ModelPath,
		"batch_size", cfg.BatchSize,
	)

	if err := worker.Run(ctx); err != nil && ctx.Err() == nil {
		slog.Error("inference worker error", "err", err)
		os.Exit(1)
	}
}
