#include <gtest/gtest.h>

#include <map>

#include "CameraDirectory.h"
#include "EdgeConfig.h"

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
  EXPECT_DOUBLE_EQ(c.options.preview_fps, 10.0);
  EXPECT_EQ(c.options.preview_width, 1280);
  EXPECT_EQ(c.options.preview_quality, 80);
  EXPECT_EQ(c.options.source.detail_max_width, 2560)
      << "plates are read from the camera's own picture";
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
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_DETAIL_MAX_WIDTH", "10"))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(bad("EDGE_STATS_INTERVAL_SECONDS", "0"))),
               ConfigError);
}

TEST(EdgeConfig, AtMostFourCamerasByDefaultAndTheLimitCanBeChanged) {
  EXPECT_EQ(EdgeConfig::from_env(from_map({})).options.max_cameras, 4U)
      << "an NVR may offer 60 channels; one board analyses a few";
  EXPECT_EQ(EdgeConfig::from_env(from_map({{"MAX_ACTIVE_CAMERAS", "10"}})).options.max_cameras,
            10U);
  EXPECT_EQ(EdgeConfig::from_env(from_map({{"MAX_ACTIVE_CAMERAS", "0"}})).options.max_cameras, 0U)
      << "0 = no limit";
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(from_map({{"MAX_ACTIVE_CAMERAS", "-1"}}))),
               ConfigError);
  EXPECT_THROW(static_cast<void>(EdgeConfig::from_env(from_map({{"MAX_ACTIVE_CAMERAS", "all"}}))),
               ConfigError);
}

TEST(EdgeConfig, TheDetailPictureCanBeCappedOrSwitchedOff) {
  EXPECT_EQ(EdgeConfig::from_env(from_map({{"EDGE_DETAIL_MAX_WIDTH", "1920"}}))
                .options.source.detail_max_width,
            1920);
  EXPECT_EQ(EdgeConfig::from_env(from_map({{"EDGE_DETAIL_MAX_WIDTH", "0"}}))
                .options.source.detail_max_width,
            0);
}

TEST(EdgeConfig, AiSubstreamIsOnByDefaultAndCanBeDisabled) {
  EXPECT_TRUE(EdgeConfig::from_env(from_map({})).ai_substream);
  EXPECT_FALSE(EdgeConfig::from_env(from_map({{"EDGE_AI_SUBSTREAM", "false"}})).ai_substream);
}

TEST(AiStream, VendorUrlsAreMappedToTheirSubStream) {
  using sentinel::edge::ai_stream_url;
  // Dahua / Amcrest
  EXPECT_EQ(ai_stream_url("rtsp://u:p@h/cam/realmonitor?channel=1&subtype=0"),
            "rtsp://u:p@h/cam/realmonitor?channel=1&subtype=1");
  // Hikvision: 101 -> 102, 1001 (channel 10) -> 1002, but 1012 / 102 stay untouched
  EXPECT_EQ(ai_stream_url("rtsp://h:554/Streaming/Channels/101"),
            "rtsp://h:554/Streaming/Channels/102");
  EXPECT_EQ(ai_stream_url("rtsp://h/streaming/channels/1001?x=1"),
            "rtsp://h/streaming/channels/1002?x=1");
  EXPECT_EQ(ai_stream_url("rtsp://h/Streaming/Channels/102"), "rtsp://h/Streaming/Channels/102");
  EXPECT_EQ(ai_stream_url("rtsp://h/Streaming/Channels/1012"), "rtsp://h/Streaming/Channels/1012");
  // Unknown vendor / video file: unchanged
  EXPECT_EQ(ai_stream_url("rtsp://h/live/main"), "rtsp://h/live/main");
  EXPECT_EQ(ai_stream_url("/videos/a.mp4"), "/videos/a.mp4");
}

TEST(AiStream, CameraListUsesSubStreamUnlessAnExplicitAiUrlIsGiven) {
  const std::string json = R"([
    {"id":"a","rtsp_url":"rtsp://h/x?subtype=0"},
    {"id":"b","rtsp_url":"rtsp://h/x?subtype=0","ai_rtsp_url":"rtsp://h/custom-sub"}])";
  const auto on = sentinel::edge::parse_cameras_json(json, true);
  ASSERT_EQ(on.size(), 2U);
  EXPECT_EQ(on[0].url, "rtsp://h/x?subtype=1");
  EXPECT_EQ(on[1].url, "rtsp://h/custom-sub");
  const auto off = sentinel::edge::parse_cameras_json(json, false);
  EXPECT_EQ(off[0].url, "rtsp://h/x?subtype=0");
  EXPECT_EQ(off[1].url, "rtsp://h/custom-sub");  // an explicit AI url is always honoured
}
