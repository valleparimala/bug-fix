#pragma once
// Phase 5b: RabbitMQ transport on rabbitmq-c. Mirrors the Python worker's broker usage:
// durable frame queue bound to the shared exchange (`frames.sampled.*`), prefetch 1, manual acks,
// publisher confirms with persistent messages. One instance owns one connection + one channel.

#include <memory>
#include <string>

#include "worker/Transport.hpp"

namespace sentinel::worker {

struct AmqpConfig {
  std::string url;       // amqp://user:password@host:port/vhost (amqps is not supported yet)
  std::string exchange;  // shared exchange for frames and events
  std::string queue;     // frame queue to consume (declared durable here)
  std::string binding_key{"frames.sampled.*"};
  int prefetch{1};
  int heartbeat_seconds{60};
  bool consume{true};  // false: publish-only connection (no queue declare/bind/consume)
  std::chrono::milliseconds connect_timeout{10000};
  std::chrono::milliseconds confirm_timeout{10000};
};

// The virtual host to log in to for a parsed URL path. An empty vhost (`amqp://host/`) means the
// default "/" - pika, which the Python worker uses, behaves the same - while an explicit
// `%2f` or any named vhost is kept as is.
[[nodiscard]] std::string effective_vhost(const char* parsed_vhost);

// Connects, declares the queue, binds it and starts consuming. Throws TransportError.
[[nodiscard]] std::unique_ptr<ITransport> connect_amqp(const AmqpConfig& config);

}  // namespace sentinel::worker
