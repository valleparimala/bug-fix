#pragma once
// Receiving side of the message broker: what a consumer needs.

#include <chrono>
#include <cstdint>
#include <optional>

#include "TransportTypes.h"

namespace sentinel::worker {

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

}  // namespace sentinel::worker
