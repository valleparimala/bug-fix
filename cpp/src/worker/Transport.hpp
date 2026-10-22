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

class ITransport {
 public:
  ITransport() = default;
  virtual ~ITransport() = default;
  ITransport(const ITransport&) = delete;
  ITransport& operator=(const ITransport&) = delete;
  ITransport(ITransport&&) = delete;
  ITransport& operator=(ITransport&&) = delete;

  // Next message, or nullopt when nothing arrived within `timeout`. Throws TransportError.
  virtual std::optional<Delivery> next(std::chrono::milliseconds timeout) = 0;
  virtual void ack(std::uint64_t tag) = 0;
  // Persistent publish; returns once the broker confirmed it. Throws TransportError.
  virtual void publish(const std::string& routing_key, const std::string& body) = 0;
};

}  // namespace sentinel::worker
