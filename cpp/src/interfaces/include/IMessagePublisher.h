#pragma once
// Sending side of the message broker: what a producer needs (the event sinks and the live preview
// depend on this alone).

#include <string>

#include "TransportTypes.h"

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

  // Like publish(), but tells whether any queue took the message: false = nobody is subscribed to
  // `routing_key` right now (the live view uses it to pause cameras nobody watches). Publishers
  // that cannot tell report true. Throws TransportError.
  [[nodiscard]] virtual bool publish_if_routed(const std::string& routing_key,
                                               const std::string& body) {
    publish(routing_key, body);
    return true;
  }
};

}  // namespace sentinel::worker
