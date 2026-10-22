// sentinel_edge: ingestion + inference in one process (replaces the Go ingestion's AI path and the
// Python worker). Reads camera streams itself (libav), gates static frames, runs the ALPR pipeline
// and publishes events to RabbitMQ (existing archiver / API / dashboard) and optionally MQTT.
//
// Configuration: see src/edge/EdgeConfig.hpp, plus the worker variables (RABBITMQ_URL, CONF_*, ...)
// and SENTINEL_MODELS_DIR (default /app/models).

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

#include "core/Config.hpp"
#include "core/Log.hpp"
#include "core/Uuid.hpp"
#include "edge/CameraDirectory.hpp"
#include "edge/EdgeConfig.hpp"
#include "edge/EdgeService.hpp"
#include "edge/EventSink.hpp"
#include "pipeline/AlprPipeline.hpp"

namespace {

std::atomic<bool> g_stop{false};
static_assert(std::atomic<bool>::is_always_lock_free, "stop flag is set from a signal handler");

extern "C" void on_signal(int /*signum*/) { g_stop.store(true); }

void install_signal_handlers() {
  struct sigaction sa {};
  sa.sa_handler = on_signal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
}

double unix_seconds() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::unique_ptr<sentinel::infer::DetectorEngine> make_detector(const std::string& path,
                                                               int threads) {
  sentinel::infer::BackendOptions options;
  options.threads = threads;
  options.input_shapes = {{"image", {1, 3, 640, 640}}, {"scale_factor", {1, 2}}};
  return std::make_unique<sentinel::infer::DetectorEngine>(
      sentinel::infer::load_openvino_model(path, options), 640);
}

std::vector<sentinel::edge::CameraConfig> parse_static_cameras(const std::string& json) {
  return sentinel::edge::parse_cameras_json(json);
}

}  // namespace

int main() {
  using namespace sentinel;
  try {
    const core::EnvLookup env = core::AppConfig::process_env();
    const core::AppConfig config = core::AppConfig::from_env(env);
    const edge::EdgeConfig edge_config = edge::EdgeConfig::from_env(env);
    core::log_info("effective configuration:\n" + config.describe());

    // NOLINTNEXTLINE(concurrency-mt-unsafe): read once before any thread exists.
    const char* models_env = std::getenv("SENTINEL_MODELS_DIR");
    const std::string models = models_env != nullptr ? models_env : "/app/models";
    core::log_info("loading models from " + models);

    infer::BackendOptions ocr_options;
    ocr_options.threads = config.cpu_threads;
    auto ocr = std::make_unique<infer::OcrEngine>(
        infer::load_openvino_model(models + "/ocr_rec.onnx", ocr_options), models + "/en_dict.txt");
    core::UuidGenerator vehicle_ids;
    pipeline::AlprPipeline pipeline(
        config, make_detector(models + "/stage1_vehicle.onnx", config.cpu_threads),
        make_detector(models + "/stage2_plate.onnx", config.cpu_threads), std::move(ocr),
        [&vehicle_ids] { return vehicle_ids.next().substr(0, 8); }, unix_seconds);

    // Where events go.
    std::vector<std::unique_ptr<edge::IEventSink>> sinks;
    sinks.push_back(
        edge::make_amqp_sink(config.rabbitmq_url, config.rabbitmq_exchange, "events.detection"));
    if (!edge_config.mqtt_url.empty()) {
      core::log_info("MQTT output enabled: " + edge_config.mqtt_url);
      sinks.push_back(edge::make_mqtt_sink(edge_config.mqtt_url, edge_config.mqtt_topic_prefix,
                                           "sentinel-edge"));
    }
    edge::CompositeSink sink(std::move(sinks));

    // Which cameras to read.
    std::unique_ptr<edge::ICameraDirectory> directory;
    if (!edge_config.cameras_json.empty()) {
      core::log_info("using the static camera list from SENTINEL_CAMERAS");
      directory = edge::make_static_directory(parse_static_cameras(edge_config.cameras_json));
    } else {
      core::log_info("polling cameras from " + edge_config.api_url);
      directory = edge::make_api_directory(edge_config.api_url);
    }

    core::UuidGenerator event_ids;
    edge::EdgeService service(
        edge_config.options, *directory,
        [](const edge::CameraConfig& cam, const ingest::SourceOptions& opts) {
          return ingest::open_ffmpeg_source(cam.url, opts);
        },
        pipeline, sink, [&event_ids] { return event_ids.next(); }, unix_seconds);

    install_signal_handlers();
    core::log_info("edge service running");
    service.run(g_stop);
    core::log_info("edge service stopped cleanly");
    return 0;
  } catch (const core::ConfigError& e) {
    core::log_error(std::string("invalid configuration: ") + e.what());
    return 1;
  } catch (const std::exception& e) {
    core::log_error(std::string("fatal: ") + e.what());
    return 2;
  }
}
