#pragma once
// Factories for the event sinks (Factory pattern): the composition root (main) picks the outputs
// from the configuration and only ever holds IEventSink.

#include <memory>
#include <string>

#include "IEventSink.h"

namespace sentinel::edge {

// RabbitMQ (see AmqpEventSink).
[[nodiscard]] std::unique_ptr<IEventSink> make_amqp_sink(const std::string& url,
                                                         const std::string& exchange,
                                                         const std::string& routing_key);

// MQTT (see MqttEventSink).
[[nodiscard]] std::unique_ptr<IEventSink> make_mqtt_sink(const std::string& broker_uri,
                                                         const std::string& topic_prefix,
                                                         const std::string& client_id);

}  // namespace sentinel::edge
