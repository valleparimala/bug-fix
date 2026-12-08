#include "sinks/AmqpEventSink.h"

#include <chrono>
#include <stdexcept>
#include <utility>

#include "Log.h"

namespace sentinel::edge {

constexpr core::Logger kLog{"AmqpEventSink"};

AmqpEventSink::AmqpEventSink(std::string url, std::string exchange, std::string routing_key)
    : routing_key_(std::move(routing_key)) {
  config_.url = std::move(url);
  config_.exchange = std::move(exchange);
  config_.consume = false;  // publish-only connection
  // Short: with the broker down, a long wait per event only delays the pipeline and shutdown.
  config_.connect_timeout = std::chrono::milliseconds(3000);
}

void AmqpEventSink::publish(const events::DetectionEvent& event) {
  const std::string body = events::to_json(event);
  // One reconnect attempt per event: a broker restart costs at most one failed event, never a
  // stall.
  for (int attempt = 0; attempt < 2; ++attempt) {
    try {
      if (!transport_) {
        transport_ = worker::connect_amqp(config_);
      }
      transport_->publish(routing_key_, body);
      return;
    } catch (const worker::TransportError& e) {
      transport_.reset();
      if (attempt == 1) {
        throw std::runtime_error(std::string("RabbitMQ publish failed: ") + e.what());
      }
      kLog.warn(std::string("RabbitMQ connection lost, reconnecting: ") + e.what());
    }
  }
}

}  // namespace sentinel::edge
