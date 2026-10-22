#pragma once
// Phase 6: where finished events go. The edge service only knows this interface; RabbitMQ (for
// the existing Go archiver / API / dashboard) and MQTT (brief: lightweight distribution to
// Home Assistant, webhooks, ...) are two implementations that can run side by side.

#include <memory>
#include <string>
#include <vector>

#include "events/EventJson.hpp"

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

// Fans an event out to several sinks; one failing sink does not stop the others.
class CompositeSink final : public IEventSink {
 public:
  explicit CompositeSink(std::vector<std::unique_ptr<IEventSink>> sinks)
      : sinks_(std::move(sinks)) {}
  void publish(const events::DetectionEvent& event) override;

 private:
  std::vector<std::unique_ptr<IEventSink>> sinks_;
};

// RabbitMQ: JSON incl. the frame as base64 JPEG on `routing_key` (events.detection), persistent,
// with publisher confirms. Connects lazily and reconnects after a failure.
[[nodiscard]] std::unique_ptr<IEventSink> make_amqp_sink(const std::string& url,
                                                         const std::string& exchange,
                                                         const std::string& routing_key);

// MQTT: JSON WITHOUT the frame (lightweight) on `<topic_prefix>/<camera_id>/events`, QoS 1.
[[nodiscard]] std::unique_ptr<IEventSink> make_mqtt_sink(const std::string& broker_uri,
                                                         const std::string& topic_prefix,
                                                         const std::string& client_id);

}  // namespace sentinel::edge
