#pragma once
// Phase 5b: RabbitMQ transport on rabbitmq-c. Mirrors the Python worker's broker usage:
// durable frame queue bound to the shared exchange (`frames.sampled.*`), prefetch 1, manual acks,
// publisher confirms with persistent messages. One instance owns one connection + one channel.

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "ITransport.h"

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

// RabbitMQ implementation of ITransport. The rabbitmq-c connection lives in Impl (pimpl), so no
// other file includes the AMQP library. Throws TransportError when it cannot connect.
class AmqpTransport final : public ITransport {
 public:
  explicit AmqpTransport(AmqpConfig config);
  ~AmqpTransport() override;

  AmqpTransport(const AmqpTransport&) = delete;
  AmqpTransport& operator=(const AmqpTransport&) = delete;
  AmqpTransport(AmqpTransport&&) = delete;
  AmqpTransport& operator=(AmqpTransport&&) = delete;

  std::optional<Delivery> next(std::chrono::milliseconds timeout) override;
  void ack(std::uint64_t tag) override;
  void publish(const std::string& routing_key, const std::string& body) override;
  // Publishes with the AMQP mandatory flag: the broker returns a message no queue is bound for.
  [[nodiscard]] bool publish_if_routed(const std::string& routing_key,
                                       const std::string& body) override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

// The virtual host to log in to for a parsed URL path. An empty vhost (`amqp://host/`) means the
// default "/" - pika, which the Python worker uses, behaves the same - while an explicit
// `%2f` or any named vhost is kept as is.
[[nodiscard]] std::string effective_vhost(const char* parsed_vhost);

// Connects, declares the queue, binds it and starts consuming. Throws TransportError.
[[nodiscard]] std::unique_ptr<ITransport> connect_amqp(const AmqpConfig& config);

}  // namespace sentinel::worker
