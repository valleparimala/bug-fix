#include "infer/ModelSet.hpp"

#include <utility>

#include "infer/InferenceModel.hpp"

namespace sentinel::infer {

ModelSet load_models(const core::AppConfig& config, const std::string& models_dir) {
  BackendOptions common;
  common.backend = config.inference_backend;
  common.threads = config.cpu_threads;

  BackendOptions detector =
      common;  // fixed shapes: batch 1, 640x640 (OpenVINO needs them; RKNN has them)
  detector.input_shapes = {{"image", {1, 3, 640, 640}}, {"scale_factor", {1, 2}}};

  const auto path = [&](const std::string& stem) {
    return resolve_model_file(models_dir, stem, config.inference_backend);
  };

  ModelSet set;
  set.vehicles = std::make_unique<DetectorEngine>(load_model(path("stage1_vehicle"), detector),
                                                  config.preprocess_target_size);
  set.plates = std::make_unique<DetectorEngine>(load_model(path("stage2_plate"), detector),
                                                config.preprocess_target_size);
  set.ocr =
      std::make_unique<OcrEngine>(load_model(path("ocr_rec"), common), models_dir + "/en_dict.txt");
  return set;
}

}  // namespace sentinel::infer
