// sentinel_worker: the C++ replacement of cpp/tests/golden/reference/demo_paddle.py (the former
// Python worker). Consumes sampled frames from RabbitMQ, runs the ALPR pipeline and publishes
// events.detection.
//
// Environment: same variables as the Python worker (RABBITMQ_URL, CONF_VEHICLE, ...), plus
//   SENTINEL_MODELS_DIR  directory with stage1_vehicle.onnx, stage2_plate.onnx, ocr_rec.onnx,
//                        en_dict.txt (default /app/models)

#include <atomic>
#include <chrono>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

#include "core/Config.hpp"
#include "core/Log.hpp"
#include "core/Shutdown.hpp"
#include "core/Uuid.hpp"
#include "infer/InferenceModel.hpp"
#include "infer/ModelSet.hpp"
#include "pipeline/AlprPipeline.hpp"
#include "worker/AmqpTransport.hpp"
#include "worker/Worker.hpp"

namespace {

double unix_seconds() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

}  // namespace

int main() {
  namespace core = sentinel::core;
  namespace infer = sentinel::infer;
  try {
    const core::EnvLookup env = core::AppConfig::process_env();
    core::init_logging(env);
    core::log_info("starting", {{"service", "sentinel_worker"},
                                {"openvino", infer::backend_available("openvino") ? "yes" : "no"},
                                {"rknn", infer::backend_available("rknn") ? "yes" : "no"}});
    const core::AppConfig config = core::AppConfig::from_env(env);
    core::log_info("effective configuration:\n" + config.describe());

    const std::string models = env("SENTINEL_MODELS_DIR").value_or("/app/models");

    core::log_info("loading models from " + models);
    infer::ModelSet models_loaded = infer::load_models(config, models);
    core::UuidGenerator vehicle_ids;
    sentinel::pipeline::AlprPipeline pipeline(
        config, std::move(models_loaded.vehicles), std::move(models_loaded.plates),
        std::move(models_loaded.ocr), [&vehicle_ids] { return vehicle_ids.next().substr(0, 8); },
        unix_seconds);

    core::UuidGenerator event_ids;
    sentinel::worker::Worker worker(
        [&pipeline](const std::string& camera, const cv::Mat& frame) {
          return pipeline.process(camera, frame);
        },
        "events.detection", [&event_ids] { return event_ids.next(); }, unix_seconds);
    worker.set_frame_budget(config, pipeline.stats());

    sentinel::worker::AmqpConfig amqp;
    amqp.url = config.rabbitmq_url;
    amqp.exchange = config.rabbitmq_exchange;
    amqp.queue = config.rabbitmq_frames_queue;

    core::install_shutdown_handlers();
    worker.run([&amqp] { return sentinel::worker::connect_amqp(amqp); },
               core::shutdown_requested());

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
