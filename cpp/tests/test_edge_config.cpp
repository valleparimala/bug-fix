#include <gtest/gtest.h>

#include <map>

#include "edge/EdgeConfig.hpp"

using sentinel::core::ConfigError;
using sentinel::core::EnvLookup;
using sentinel::edge::EdgeConfig;

namespace {
EnvLookup from_map(std::map<std::string, std::string> vars) {
  return [vars = std::move(vars)](std::string_view name) -> std::optional<std::string> {
    const auto it = vars.find(std::string(name));
    if (it == vars.end()) return std::nullopt;
    return it->second;
  };
}
}  // namespace

TEST(EdgeConfig, DefaultsMatchTheDocumentedBehaviour) {
  const EdgeConfig c = EdgeConfig::from_env(from_map({}));
  EXPECT_EQ(c.api_url, "http://api:8000");
  EXPECT_TRUE(c.cameras_json.empty());
  EXPECT_TRUE(c.mqtt_url.empty());
  EXPECT_EQ(c.mqtt_topic_prefix, "sentinel");
  EXPECT_EQ(c.options.source.width, 1280);
  EXPECT_EQ(c.options.source.height, 720);
  EXPECT_DOUBLE_EQ(c.options.source.target_fps, 5.0);
  EXPECT_TRUE(c.options.source.loop) << "video files act as live cameras by default";
  EXPECT_TRUE(c.options.source.realtime);
  EXPECT_TRUE(c.options.source.hwaccel.empty()) << "software decoding unless asked otherwise";
  EXPECT_TRUE(c.options.motion_gate);
  EXPECT_EQ(c.options.queue_capacity, 8U);
  EXPECT_EQ(c.options.stats_interval, std::chrono::seconds(30));
}

TEST(EdgeConfig, EnvironmentOverridesAreApplied) {
  const EdgeConfig c =
      EdgeConfig::from_env(from_map({{"EDGE_API_URL", "http://10.0.0.5:8000"},
                                     {"FRAME_WIDTH", "960"},
                                     {"FRAME_HEIGHT", "540"},
                                     {"EDGE_TARGET_FPS", "2.5"},
                                     {"EDGE_HWACCEL", "vaapi"},
                                     {"EDGE_HWACCEL_DEVICE", "/dev/dri/renderD128"},
                                     {"EDGE_MOTION_GATE", "off"},
                                     {"EDGE_MOTION_MIN_CHANGED", "0.01"},
                                     {"EDGE_LOOP_FILES", "false"},
                                     {"EDGE_QUEUE_CAPACITY", "16"},
                                     {"EDGE_STATS_INTERVAL_SECONDS", "5"},
                                     {"MQTT_URL", "tcp://mosquitto:1883"}}));
  EXPECT_EQ(c.api_url, "http://10.0.0.5:8000");
  EXPECT_EQ(c.options.source.width, 960);
  EXPECT_EQ(c.options.source.height, 540);
  EXPECT_DOUBLE_EQ(c.options.source.target_fps, 2.5);
  EXPECT_EQ(c.options.source.hwaccel, "vaapi");
  EXPECT_EQ(c.options.source.hwaccel_device, "/dev/dri/renderD128");
  EXPECT_FALSE(c.options.motion_gate);
  EXPECT_DOUBLE_EQ(c.options.motion.min_changed_fraction, 0.01);
  EXPECT_FALSE(c.options.source.loop);
  EXPECT_EQ(c.options.queue_capacity, 16U);
  EXPECT_EQ(c.options.stats_interval, std::chrono::seconds(5));
  EXPECT_EQ(c.mqtt_url, "tcp://mosquitto:1883");
}

TEST(EdgeConfig, InvalidValuesAreRejected) {
  const auto bad = [](const char* var, const char* value) { return from_map({{var, value}}); };
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_TARGET_FPS", "fast"))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_TARGET_FPS", "-1"))), ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("FRAME_WIDTH", "10"))), ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_QUEUE_CAPACITY", "0"))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_MOTION_MIN_CHANGED", "2"))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_MOTION_GATE", "maybe"))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_DECODE_THREADS", "0"))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_STATS_INTERVAL_SECONDS", "0"))),
               ConfigError);
}
