#include "EdgeConfig.h"

#include "EnvReader.h"

namespace sentinel::edge {
namespace {

// The AI frame is 1280x720; plates are read from the camera's own picture, up to this wide.
constexpr int kDefaultDetailWidth = 2560;
// Cameras read at once unless MAX_ACTIVE_CAMERAS says otherwise: what one board can analyse (the
// API applies the same default when cameras are switched on).
constexpr int kDefaultMaxCameras = 4;

void require(bool ok, const char* message) {
  if (!ok) {
    throw core::ConfigError(message);
  }
}

}  // namespace

EdgeConfig EdgeConfig::from_env(const core::EnvLookup& lookup) {
  EdgeConfig c;
  const core::EnvReader r(lookup);
  EdgeOptions& o = c.options;

  r.read("edge_api_url", c.api_url);
  r.read("sentinel_cameras", c.cameras_json);
  r.read("edge_ai_substream", c.ai_substream);
  r.read("mqtt_url", c.mqtt_url);
  r.read("mqtt_topic_prefix", c.mqtt_topic_prefix);

  r.read("frame_width", o.source.width);
  r.read("frame_height", o.source.height);
  r.read("edge_target_fps", o.source.target_fps);
  r.read("edge_decode_threads", o.source.decode_threads);
  o.source.detail_max_width = kDefaultDetailWidth;
  r.read("edge_detail_max_width", o.source.detail_max_width);
  r.read("edge_hwaccel", o.source.hwaccel);
  r.read("edge_hwaccel_device", o.source.hwaccel_device);
  o.source.loop = true;  // video files stand in for live cameras (same as the Go ingestion)
  o.source.realtime = true;
  r.read("edge_loop_files", o.source.loop);
  r.read("edge_files_once", o.files_once);
  r.read("edge_realtime_files", o.source.realtime);

  int queue = static_cast<int>(o.queue_capacity);
  r.read("edge_queue_capacity", queue);
  require(queue >= 1, "EDGE_QUEUE_CAPACITY must be >= 1");
  o.queue_capacity = static_cast<std::size_t>(queue);

  int max_cameras = kDefaultMaxCameras;
  r.read("max_active_cameras", max_cameras);
  require(max_cameras >= 0, "MAX_ACTIVE_CAMERAS must be >= 0 (0 = no limit)");
  o.max_cameras = static_cast<std::size_t>(max_cameras);

  int stats_seconds = static_cast<int>(o.stats_interval.count() / 1000);
  r.read("edge_stats_interval_seconds", stats_seconds);
  require(stats_seconds >= 1, "EDGE_STATS_INTERVAL_SECONDS must be >= 1");
  o.stats_interval = std::chrono::milliseconds(stats_seconds * 1000);

  r.read("edge_preview_fps", o.preview_fps);
  require(o.preview_fps >= 0.0 && o.preview_fps <= 30.0, "EDGE_PREVIEW_FPS must be within [0, 30]");
  r.read("edge_preview_width", o.preview_width);
  require(o.preview_width == 0 || (o.preview_width >= 64 && o.preview_width <= 4096),
          "EDGE_PREVIEW_WIDTH must be 0 or within [64, 4096]");
  r.read("edge_preview_jpeg_quality", o.preview_quality);
  require(o.preview_quality >= 1 && o.preview_quality <= 100,
          "EDGE_PREVIEW_JPEG_QUALITY must be within [1, 100]");
  r.read("edge_preview_idle_probe_seconds", o.preview_idle_probe_seconds);
  require(
      o.preview_idle_probe_seconds >= 0.0 && o.preview_idle_probe_seconds <= 4.0,
      "EDGE_PREVIEW_IDLE_PROBE_SECONDS must be within [0, 4] (the API closes a stream after 5 s "
      "without a picture)");

  r.read("edge_motion_gate", o.motion_gate);
  r.read("edge_motion_min_changed", o.motion.min_changed_fraction);
  r.read("edge_motion_hold_seconds", o.motion.hold_seconds);

  require(o.source.width >= 64 && o.source.height >= 64,
          "FRAME_WIDTH / FRAME_HEIGHT must be >= 64");
  require(o.source.target_fps >= 0.0, "EDGE_TARGET_FPS must be >= 0");
  require(o.source.decode_threads >= 1, "EDGE_DECODE_THREADS must be >= 1");
  require(o.source.detail_max_width == 0 ||
              (o.source.detail_max_width >= 64 && o.source.detail_max_width <= 7680),
          "EDGE_DETAIL_MAX_WIDTH must be 0 or within [64, 7680]");
  require(o.motion.min_changed_fraction >= 0.0 && o.motion.min_changed_fraction <= 1.0,
          "EDGE_MOTION_MIN_CHANGED must be within [0, 1]");
  require(o.motion.hold_seconds >= 0.0, "EDGE_MOTION_HOLD_SECONDS must be >= 0");
  return c;
}

}  // namespace sentinel::edge
