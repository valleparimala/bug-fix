#pragma once
// Phase 5b: the message-broker boundary. The worker only sees this interface, so its logic is
// tested without a broker and the RabbitMQ implementation (AmqpTransport) is swappable (MQTT in
// phase 6).

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace sentinel::worker {

// Connection-level failure: the worker reconnects and the unacknowledged message is redelivered.
class TransportError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct Delivery {
  std::uint64_t tag{0};
  std::string body;
};

// Receiving side: what a consumer needs.
class IMessageConsumer {
 public:
  IMessageConsumer() = default;
  virtual ~IMessageConsumer() = default;
  IMessageConsumer(const IMessageConsumer&) = delete;
  IMessageConsumer& operator=(const IMessageConsumer&) = delete;
  IMessageConsumer(IMessageConsumer&&) = delete;
  IMessageConsumer& operator=(IMessageConsumer&&) = delete;

  // Next message, or nullopt when nothing arrived within `timeout`. Throws TransportError.
  virtual std::optional<Delivery> next(std::chrono::milliseconds timeout) = 0;
  virtual void ack(std::uint64_t tag) = 0;
};

// Sending side: what a producer needs (the event sinks depend on this alone).
class IMessagePublisher {
 public:
  IMessagePublisher() = default;
  virtual ~IMessagePublisher() = default;
  IMessagePublisher(const IMessagePublisher&) = delete;
  IMessagePublisher& operator=(const IMessagePublisher&) = delete;
  IMessagePublisher(IMessagePublisher&&) = delete;
  IMessagePublisher& operator=(IMessagePublisher&&) = delete;

  // Persistent publish; returns once the broker confirmed it. Throws TransportError.
  virtual void publish(const std::string& routing_key, const std::string& body) = 0;
};

// A full broker connection (the queue worker consumes, acknowledges and publishes on one).
class ITransport : public IMessageConsumer, public IMessagePublisher {};

}  // namespace sentinel::worker
