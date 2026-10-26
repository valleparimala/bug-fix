#include "edge/EventSink.hpp"

#include <mqtt/client.h>

#include <chrono>
#include <exception>
#include <stdexcept>
#include <utility>

#include "core/Log.hpp"
#include "worker/AmqpTransport.hpp"

namespace sentinel::edge {
namespace {

class AmqpEventSink final : public IEventSink {
 public:
  AmqpEventSink(std::string url, std::string exchange, std::string routing_key)
      : routing_key_(std::move(routing_key)) {
    config_.url = std::move(url);
    config_.exchange = std::move(exchange);
    config_.consume = false;  // publish-only connection
  }

  void publish(const events::DetectionEvent& event) override {
    const std::string body = events::to_json(event);
    // One reconnect attempt per event: a broker restart costs at most one failed event, never a
    // stall.
    for (int attempt = 0; attempt < 2; ++attempt) {
      try {
        if (!transport_) {
          transport_ = worker::connect_amqp(config_);
        }
        transport_->publish(routing_key_, body);
        return;
      } catch (const worker::TransportError& e) {
        transport_.reset();
        if (attempt == 1) {
          throw std::runtime_error(std::string("RabbitMQ publish failed: ") + e.what());
        }
        core::log_warn(std::string("RabbitMQ connection lost, reconnecting: ") + e.what());
      }
    }
  }

 private:
  worker::AmqpConfig config_;
  std::string routing_key_;
  std::unique_ptr<worker::IMessagePublisher> transport_;
};

class MqttEventSink final : public IEventSink {
 public:
  MqttEventSink(const std::string& uri, std::string prefix, const std::string& client_id)
      : prefix_(std::move(prefix)), client_(uri, client_id) {
    options_.set_clean_session(true);
    options_.set_automatic_reconnect(std::chrono::seconds(1), std::chrono::seconds(30));
    options_.set_connect_timeout(std::chrono::seconds(5));
  }

  void publish(const events::DetectionEvent& event) override {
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

}  // namespace

void CompositeSink::publish(const events::DetectionEvent& event) {
  std::string failures;
  for (const auto& sink : sinks_) {
    try {
      sink->publish(event);
    } catch (const std::exception& e) {
      failures += std::string(failures.empty() ? "" : "; ") + e.what();
    }
  }
  if (!failures.empty()) {
    throw std::runtime_error(failures);
  }
}

std::unique_ptr<IEventSink> make_amqp_sink(const std::string& url, const std::string& exchange,
                                           const std::string& routing_key) {
  return std::make_unique<AmqpEventSink>(url, exchange, routing_key);
}

std::unique_ptr<IEventSink> make_mqtt_sink(const std::string& broker_uri,
                                           const std::string& topic_prefix,
                                           const std::string& client_id) {
  return std::make_unique<MqttEventSink>(broker_uri, topic_prefix, client_id);
}

}  // namespace sentinel::edge
