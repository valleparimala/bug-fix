package alerting

import (
	"context"
	"encoding/json"
	"fmt"
	"log/slog"

	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/db/repository"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

type Worker struct {
	consumer   *rabbitmq.Consumer
	alertRepo  *repository.AlertRepo
	engine     *Engine
	dispatcher *Dispatcher
	queue      string
}

func NewWorker(consumer *rabbitmq.Consumer, alertRepo *repository.AlertRepo,
	engine *Engine, dispatcher *Dispatcher, queue string) *Worker {
	return &Worker{
		consumer:   consumer,
		alertRepo:  alertRepo,
		engine:     engine,
		dispatcher: dispatcher,
		queue:      queue,
	}
}

func (w *Worker) Run(ctx context.Context) error {
	slog.Info("alerting worker started")
	return w.consumer.Consume(ctx, w.queue, rabbitmq.RoutingKeyEvents, "alerting-worker", 32, w.handle)
}

func (w *Worker) handle(ctx context.Context, body []byte) error {
	var event models.DetectionEvent
	if err := json.Unmarshal(body, &event); err != nil {
		return fmt.Errorf("unmarshal event: %w", err)
	}
	if !event.IsAlert {
		return nil
	}

	rules, err := w.alertRepo.ListRules(ctx)
	if err != nil {
		return fmt.Errorf("load rules: %w", err)
	}

	matched := w.engine.Match(ctx, event, rules)
	for _, rule := range matched {
		if err := w.dispatcher.Dispatch(ctx, rule, event); err != nil {
			slog.Error("dispatch failed", "rule", rule.Name, "err", err)
		}
	}
	return nil
}
