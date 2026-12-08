// sentinel_edge: ingestion + inference in one process (replaces the Go ingestion's AI path and the
// Python worker). Reads camera streams itself (libav), gates static frames, runs the ALPR pipeline
// and publishes events to RabbitMQ (existing archiver / API / dashboard) and optionally MQTT.
//
// Configuration: see src/edge/EdgeConfig.h, plus the worker variables (RABBITMQ_URL, CONF_*, ...)
// and SENTINEL_MODELS_DIR (default /app/models).

#include <atomic>
#include <chrono>
#include <exception>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

#include "Config.h"
#include "Log.h"
#include "Shutdown.h"
#include "Uuid.h"
#include "CameraDirectory.h"
#include "EdgeConfig.h"
#include "EdgeService.h"
#include "FramePreview.h"
#include "sinks/CompositeSink.h"
#include "sinks/EventSinks.h"
#include "FfmpegSource.h"
#include "BackendRegistry.h"
#include "ModelSet.h"
#include "AlprPipeline.h"

namespace {

constexpr sentinel::core::Logger kLog{"EdgeMain"};

double unix_seconds() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::vector<sentinel::edge::CameraConfig> parse_static_cameras(const std::string& json,
                                                               bool ai_substream) {
  return sentinel::edge::parse_cameras_json(json, ai_substream);
}

}  // namespace

int main() {
  namespace core = sentinel::core;
  namespace edge = sentinel::edge;
  namespace infer = sentinel::infer;
  namespace ingest = sentinel::ingest;
  try {
    const core::EnvLookup env = core::AppConfig::process_env();
    core::init_logging(env);
    kLog.info("starting", {{"service", "sentinel_edge"},
                                {"openvino", infer::backend_available("openvino") ? "yes" : "no"},
                                {"rknn", infer::backend_available("rknn") ? "yes" : "no"}});
    const core::AppConfig config = core::AppConfig::from_env(env);
    const edge::EdgeConfig edge_config = edge::EdgeConfig::from_env(env);
    kLog.info("effective configuration:\n" + config.describe());

    const std::string models = env("SENTINEL_MODELS_DIR").value_or("/app/models");
    kLog.info("loading models from " + models);

    infer::ModelSet models_loaded = infer::load_models(config, models);
    core::UuidGenerator vehicle_ids;
    sentinel::pipeline::AlprPipeline pipeline(
        config, std::move(models_loaded.vehicles), std::move(models_loaded.plates),
        std::move(models_loaded.ocr), [&vehicle_ids] { return vehicle_ids.next().substr(0, 8); },
        unix_seconds);

    // Where events go.
    std::vector<std::unique_ptr<edge::IEventSink>> sinks;
    sinks.push_back(
        edge::make_amqp_sink(config.rabbitmq_url, config.rabbitmq_exchange, "events.detection"));
    if (!edge_config.mqtt_url.empty()) {
      kLog.info("MQTT output enabled", {{"broker", core::redact_url(edge_config.mqtt_url)}});
      sinks.push_back(edge::make_mqtt_sink(edge_config.mqtt_url, edge_config.mqtt_topic_prefix,
                                           "sentinel-edge"));
    }
    edge::CompositeSink sink(std::move(sinks));

    // Which cameras to read.
    std::unique_ptr<edge::ICameraDirectory> directory;
    if (!edge_config.cameras_json.empty()) {
      kLog.info("using the static camera list from SENTINEL_CAMERAS");
      directory = edge::make_static_directory(
          parse_static_cameras(edge_config.cameras_json, edge_config.ai_substream));
    } else {
      kLog.info("polling cameras from " + edge_config.api_url);
      directory = edge::make_api_directory(edge_config.api_url, edge_config.ai_substream);
    }

    // Dashboard live view (replaces the Go ingestion service): off when EDGE_PREVIEW_FPS=0.
    edge::PreviewOptions preview_options;
    preview_options.fps = edge_config.options.preview_fps;
    preview_options.jpeg_quality = edge_config.options.preview_quality;
    preview_options.width = edge_config.options.preview_width;
    preview_options.idle_probe_seconds = edge_config.options.preview_idle_probe_seconds;
    {
      // Scope of every thread owner: leaving it joins the camera and inference threads
      // (service.run) and then the live-view thread (preview's destructor), so the line below
      // is written only after all of them have finished.
      const std::unique_ptr<edge::IFramePreview> preview =
          edge::make_amqp_preview(config.rabbitmq_url, config.rabbitmq_exchange, preview_options);

      core::UuidGenerator event_ids;
      edge::EdgeService service(
          edge_config.options, *directory,
          [](const edge::CameraConfig& cam, const ingest::SourceOptions& opts) {
            return ingest::open_ffmpeg_source(cam.url, opts);
          },
          pipeline, sink, [&event_ids] { return event_ids.next(); }, unix_seconds, preview.get());

      core::install_shutdown_handlers();
      kLog.info("edge service running");
      service.run(core::shutdown_requested());
    }
    kLog.info("edge service stopped cleanly");
    return 0;
  } catch (const core::ConfigError& e) {
    kLog.error(std::string("invalid configuration: ") + e.what());
    return 1;
  } catch (const std::exception& e) {
    kLog.error(std::string("fatal: ") + e.what());
    return 2;
  }
}
