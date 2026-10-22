// sentinel_worker: the C++ replacement of internal/inference/demo_paddle.py.
// Consumes sampled frames from RabbitMQ, runs the ALPR pipeline and publishes events.detection.
//
// Environment: same variables as the Python worker (RABBITMQ_URL, CONF_VEHICLE, ...), plus
//   SENTINEL_MODELS_DIR  directory with stage1_vehicle.onnx, stage2_plate.onnx, ocr_rec.onnx,
//                        en_dict.txt (default /app/models)

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

#include "core/Config.hpp"
#include "core/Log.hpp"
#include "core/Uuid.hpp"
#include "pipeline/AlprPipeline.hpp"
#include "worker/AmqpTransport.hpp"
#include "worker/Worker.hpp"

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

}  // namespace

int main() {
  using namespace sentinel;
  try {
    const core::AppConfig config = core::AppConfig::from_env(core::AppConfig::process_env());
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

    core::UuidGenerator event_ids;
    worker::Worker worker(
        [&pipeline](const std::string& camera, const cv::Mat& frame) {
          return pipeline.process(camera, frame);
        },
        "events.detection", [&event_ids] { return event_ids.next(); }, unix_seconds);

    worker::AmqpConfig amqp;
    amqp.url = config.rabbitmq_url;
    amqp.exchange = config.rabbitmq_exchange;
    amqp.queue = config.rabbitmq_frames_queue;

    install_signal_handlers();
    worker.run([&amqp] { return worker::connect_amqp(amqp); }, g_stop);

    const auto& s = worker.stats();
    core::log_info("messages=" + std::to_string(s.messages) + " events=" +
                   std::to_string(s.events_published) + " bad=" + std::to_string(s.bad_messages) +
                   " errors=" + std::to_string(s.processing_errors));
    return 0;
  } catch (const core::ConfigError& e) {
    core::log_error(std::string("invalid configuration: ") + e.what());
    return 1;
  } catch (const std::exception& e) {
    core::log_error(std::string("fatal: ") + e.what());
    return 2;
  }
}
