#pragma once
// Where finished events go. RabbitMQ (edge/sinks/AmqpEventSink) and MQTT (edge/sinks/MqttEventSink)
// implement it and can run side by side (edge/sinks/CompositeSink).

#include "EventJson.h"

namespace sentinel::edge {

class IEventSink {
 public:
  IEventSink() = default;
  virtual ~IEventSink() = default;
  IEventSink(const IEventSink&) = delete;
  IEventSink& operator=(const IEventSink&) = delete;
  IEventSink(IEventSink&&) = delete;
  IEventSink& operator=(IEventSink&&) = delete;

  // Delivers one event. Implementations reconnect on their own; they throw std::runtime_error
  // only when the event could not be delivered (the service logs it and moves on).
  virtual void publish(const events::DetectionEvent& event) = 0;
};

}  // namespace sentinel::edge
