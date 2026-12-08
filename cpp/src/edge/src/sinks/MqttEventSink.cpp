#include "sinks/MqttEventSink.h"

#include <mqtt/client.h>

#include <chrono>
#include <stdexcept>
#include <utility>

namespace sentinel::edge {

class MqttEventSink::Impl {
 public:
  Impl(const std::string& uri, std::string prefix, const std::string& client_id)
      : prefix_(std::move(prefix)), client_(uri, client_id) {
    options_.set_clean_session(true);
    options_.set_automatic_reconnect(std::chrono::seconds(1), std::chrono::seconds(30));
    options_.set_connect_timeout(std::chrono::seconds(5));
  }

  void publish(const events::DetectionEvent& event) {
    events::DetectionEvent light = event;
    light.frame_data.clear();  // keep MQTT messages small; the frame travels via RabbitMQ / storage
    const std::string topic = prefix_ + "/" + event.camera_id + "/events";
    try {
      if (!client_.is_connected()) {
        client_.connect(options_);
      }
      client_.publish(
          mqtt::make_message(topic, events::to_json(light, /*include_frame=*/false), 1, false));
    } catch (const mqtt::exception& e) {
      throw std::runtime_error(std::string("MQTT publish failed: ") + e.what());
    }
  }

 private:
  std::string prefix_;
  mqtt::client client_;
  mqtt::connect_options options_;
};

MqttEventSink::MqttEventSink(const std::string& broker_uri, std::string topic_prefix,
                             const std::string& client_id)
    : impl_(std::make_unique<Impl>(broker_uri, std::move(topic_prefix), client_id)) {}

MqttEventSink::~MqttEventSink() = default;

void MqttEventSink::publish(const events::DetectionEvent& event) { impl_->publish(event); }

}  // namespace sentinel::edge
