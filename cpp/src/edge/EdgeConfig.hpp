#pragma once
// Phase 6: environment configuration of the edge service (on top of AppConfig).
// clang-format off
//
//   EDGE_API_URL              camera list source, default http://api:8000   (GET /api/cameras/)
//   SENTINEL_CAMERAS          static camera list as JSON, overrides the API:
//                             [{"id":"cam1","rtsp_url":"rtsp://..."}, {"id":"cam2","rtsp_url":"/videos/a.mp4"}]
//   EDGE_AI_SUBSTREAM         on/off (default on): AI reads the sub stream (Dahua subtype=1, Hikvision N02);
//                             a camera entry may set "ai_rtsp_url" to choose it explicitly
//   EDGE_TARGET_FPS           frames per second sent to the AI (default 5)
//   FRAME_WIDTH, FRAME_HEIGHT AI frame size (default 1280 x 720; existing variable names)
//   EDGE_MOTION_GATE          on/off (default on); EDGE_MOTION_MIN_CHANGED, EDGE_MOTION_HOLD_SECONDS
//   EDGE_PREVIEW_FPS          dashboard live-view images per second per camera (default 2; 0 = off). Cut
//                             from the decoded stream, so it may exceed EDGE_TARGET_FPS;
//                             EDGE_PREVIEW_WIDTH (default 0 = same as the AI frame; e.g. 640 for grid tiles,
//                             height keeps the aspect ratio); EDGE_PREVIEW_JPEG_QUALITY (default 70).
//                             Replaces the Go ingestion service
//   EDGE_QUEUE_CAPACITY       frames buffered for inference (default 8, oldest dropped)
//   EDGE_HWACCEL              "" (default) = software; auto, or vaapi, qsv, cuda, drm ...; EDGE_HWACCEL_DEVICE e.g. /dev/dri/renderD128
//   EDGE_DECODE_THREADS       software decoder threads per camera (default 2)
//   EDGE_STATS_INTERVAL_SECONDS  how often the counters are logged (default 30)
//   EDGE_LOOP_FILES, EDGE_REALTIME_FILES   play video files like live cameras (default on, on)
//   MQTT_URL                  e.g. tcp://mosquitto:1883; empty disables MQTT. MQTT_TOPIC_PREFIX (sentinel)
// clang-format on

#include <string>

#include "core/Config.hpp"
#include "edge/EdgeService.hpp"

namespace sentinel::edge {

struct EdgeConfig {
  std::string api_url{"http://api:8000"};
  std::string cameras_json;
  bool ai_substream{true};  // read the camera's low-resolution stream for the AI
  std::string mqtt_url;
  std::string mqtt_topic_prefix{"sentinel"};
  EdgeOptions options;

  // Throws core::ConfigError on unparsable or out-of-range values.
  static EdgeConfig from_env(const core::EnvLookup& lookup);
};

}  // namespace sentinel::edge
