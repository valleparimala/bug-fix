#pragma once
// MQTT event sink: JSON WITHOUT the frame (lightweight) on `<topic_prefix>/<camera_id>/events`,
// QoS 1, for Home Assistant, webhooks, ... The Paho client lives in Impl (pimpl), so no other file
// includes the MQTT library.

#include <memory>
#include <string>

#include "IEventSink.h"

namespace sentinel::edge {

class MqttEventSink final : public IEventSink {
 public:
  MqttEventSink(const std::string& broker_uri, std::string topic_prefix,
                const std::string& client_id);
  ~MqttEventSink() override;

  MqttEventSink(const MqttEventSink&) = delete;
  MqttEventSink& operator=(const MqttEventSink&) = delete;
  MqttEventSink(MqttEventSink&&) = delete;
  MqttEventSink& operator=(MqttEventSink&&) = delete;

  // Throws std::runtime_error when the broker cannot be reached.
  void publish(const events::DetectionEvent& event) override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace sentinel::edge
