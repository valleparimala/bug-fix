#include "sinks/EventSinks.h"

#include "sinks/AmqpEventSink.h"
#include "sinks/MqttEventSink.h"

namespace sentinel::edge {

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
