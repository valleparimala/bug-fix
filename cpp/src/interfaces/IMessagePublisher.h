#pragma once
// Sending side of the message broker: what a producer needs (the event sinks and the live preview
// depend on this alone).

#include <string>

#include "worker/TransportTypes.h"

namespace sentinel::worker {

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

}  // namespace sentinel::worker
