#include "ModelSet.h"

#include <chrono>
#include <utility>

#include "BackendRegistry.h"
#include "DetectorEngine.h"
#include "Log.h"
#include "OcrEngine.h"

namespace sentinel::infer {

constexpr core::Logger kLog{"ModelSet"};

ModelSet load_models(const core::AppConfig& config, const std::string& models_dir,
                     const BackendRegistry& backends) {
  BackendOptions common;
  common.backend = config.inference_backend;
  common.threads = config.cpu_threads;

  // Fixed shapes (batch 1, square input): OpenVINO needs them for these graphs and the RKNN models
  // are exported with them, so a model's size must match STAGE1/2_TARGET_SIZE.
  const auto detector_options = [&](int size) {
    BackendOptions o = common;
    const auto s = static_cast<std::size_t>(size);
    o.input_shapes = {{"image", {1, 3, s, s}}, {"scale_factor", {1, 2}}};
    return o;
  };
  BackendOptions ocr_options = common;
  if (config.ocr_cpu_threads > 0) {
    ocr_options.threads = config.ocr_cpu_threads;
  }

  const auto path = [&](const std::string& stem) {
    return backends.resolve_model_file(models_dir, stem, config.inference_backend);
  };

  ModelSet set;
  const auto load_timed = [&](const std::string& stem, const BackendOptions& options) {
    const std::string file = path(stem);
    const auto start = std::chrono::steady_clock::now();
    auto model = backends.load(file, options);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
    kLog.info("model loaded",
              {{"model", stem},
               {"file", file},
               {"backend", options.backend},
               {"threads", std::to_string(options.threads)},
               {"static_shapes", model->has_static_input_shapes() ? "true" : "false"},
               {"load_ms", std::to_string(ms)}});
    return model;
  };
  set.vehicles = std::make_unique<DetectorEngine>(
      load_timed("stage1_vehicle", detector_options(config.vehicle_target_size())),
      config.vehicle_target_size());
  set.plates = std::make_unique<DetectorEngine>(
      load_timed("stage2_plate", detector_options(config.plate_target_size())),
      config.plate_target_size());
  set.ocr =
      std::make_unique<OcrEngine>(load_timed("ocr_rec", ocr_options), models_dir + "/en_dict.txt");
  return set;
}

}  // namespace sentinel::infer
