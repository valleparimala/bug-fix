package api

import (
	"context"
	"encoding/json"
	"fmt"
	"log/slog"
	"net/http"

	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

type Server struct {
	httpServer *http.Server
	consumer   *rabbitmq.Consumer
	queue      string
	routingKey string
	hub        interface{ Broadcast(any) }
}

func NewServer(addr string, handler http.Handler) *Server {
	return &Server{
		httpServer: &http.Server{Addr: addr, Handler: handler},
	}
}

func (s *Server) WithEventConsumer(consumer *rabbitmq.Consumer, queue, routingKey string, hub interface{ Broadcast(any) }) *Server {
	s.consumer = consumer
	s.queue = queue
	s.routingKey = routingKey
	s.hub = hub
	return s
}

func (s *Server) Run(ctx context.Context) error {
	// Consume detection events and broadcast over WebSocket
	if s.consumer != nil {
		go func() {
			err := s.consumer.Consume(ctx, s.queue, s.routingKey, "api-ws", 64, func(ctx context.Context, body []byte) error {
				var event models.DetectionEvent
				if err := json.Unmarshal(body, &event); err != nil {
					return fmt.Errorf("unmarshal event: %w", err)
				}
				s.hub.Broadcast(event)
				return nil
			})
			if err != nil && ctx.Err() == nil {
				slog.Error("event consumer stopped", "err", err)
			}
		}()
	}

	slog.Info("API server listening", "addr", s.httpServer.Addr)

	go func() {
		<-ctx.Done()
		_ = s.httpServer.Shutdown(context.Background())
	}()

	if err := s.httpServer.ListenAndServe(); err != http.ErrServerClosed {
		return err
	}
	return nil
}
