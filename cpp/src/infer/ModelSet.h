#pragma once
// The three models of the ALPR pipeline, loaded with the backend chosen in the configuration.

#include <memory>
#include <string>

#include "core/Config.h"
#include "infer/BackendRegistry.h"
#include "interfaces/IObjectDetector.h"
#include "interfaces/ITextRecognizer.h"

namespace sentinel::infer {

struct ModelSet {
  std::unique_ptr<IObjectDetector> vehicles;
  std::unique_ptr<IObjectDetector> plates;
  std::unique_ptr<ITextRecognizer> ocr;
};

// Loads stage1_vehicle, stage2_plate and ocr_rec (+ en_dict.txt) from `models_dir` using
// `config.inference_backend` ("auto" prefers .rknn files when the RKNN backend is compiled in).
// Throws InferenceError (missing file, backend not available) or std::invalid_argument (bad name).
[[nodiscard]] ModelSet load_models(const core::AppConfig& config, const std::string& models_dir,
                                   const BackendRegistry& backends = default_backends());

}  // namespace sentinel::infer
