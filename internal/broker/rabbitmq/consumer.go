package rabbitmq

import (
	"context"
	"fmt"
	"log/slog"

	_ "github.com/rabbitmq/amqp091-go"
)

type Handler func(ctx context.Context, body []byte) error

type Consumer struct {
	conn     *Connection
	exchange string
}

func NewConsumer(conn *Connection) *Consumer {
	return &Consumer{conn: conn, exchange: conn.exchange}
}

// Consume binds to queue and calls handler for each message.
// On handler error the message is nacked and requeued.
// Blocks until ctx is cancelled.
func (c *Consumer) Consume(ctx context.Context, queue, routingKey, consumerTag string, prefetch int, handler Handler) error {
	ch, err := c.conn.Channel()
	if err != nil {
		return fmt.Errorf("open channel: %w", err)
	}
	defer ch.Close()

	if err := ch.Qos(prefetch, 0, false); err != nil {
		return fmt.Errorf("set qos: %w", err)
	}

	if err := DeclareQueue(ch, c.exchange, queue, routingKey); err != nil {
		return err
	}

	deliveries, err := ch.Consume(queue, consumerTag, false, false, false, false, nil)
	if err != nil {
		return fmt.Errorf("consume %q: %w", queue, err)
	}

	slog.Info("RabbitMQ consumer started", "queue", queue, "tag", consumerTag)

	for {
		select {
		case <-ctx.Done():
			return ctx.Err()
		case d, ok := <-deliveries:
			if !ok {
				return fmt.Errorf("delivery channel closed for queue %q", queue)
			}
			if err := handler(ctx, d.Body); err != nil {
				slog.Error("message handler error", "queue", queue, "err", err)
				_ = d.Nack(false, true)
				continue
			}
			_ = d.Ack(false)
		}
	}
}
