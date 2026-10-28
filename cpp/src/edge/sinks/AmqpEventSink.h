#pragma once
// RabbitMQ event sink: JSON incl. the frame as base64 JPEG on `routing_key` (events.detection),
// persistent, with publisher confirms. Connects lazily and reconnects after a failure.

#include <memory>
#include <string>

#include "interfaces/IEventSink.h"
#include "interfaces/IMessagePublisher.h"
#include "worker/AmqpTransport.h"

namespace sentinel::edge {

class AmqpEventSink final : public IEventSink {
 public:
  AmqpEventSink(std::string url, std::string exchange, std::string routing_key);

  // Throws std::runtime_error when the event could not be delivered after one reconnect.
  void publish(const events::DetectionEvent& event) override;

 private:
  worker::AmqpConfig config_;
  std::string routing_key_;
  std::unique_ptr<worker::IMessagePublisher> transport_;
};

}  // namespace sentinel::edge
