#pragma once
// The three models of the ALPR pipeline, loaded with the backend chosen in the configuration.

#include <memory>
#include <string>

#include "core/Config.hpp"
#include "infer/DetectorEngine.hpp"
#include "infer/OcrEngine.hpp"

namespace sentinel::infer {

struct ModelSet {
  std::unique_ptr<DetectorEngine> vehicles;
  std::unique_ptr<DetectorEngine> plates;
  std::unique_ptr<OcrEngine> ocr;
};

// Loads stage1_vehicle, stage2_plate and ocr_rec (+ en_dict.txt) from `models_dir` using
// `config.inference_backend` ("auto" prefers .rknn files when the RKNN backend is compiled in).
// Throws InferenceError (missing file, backend not available) or std::invalid_argument (bad name).
[[nodiscard]] ModelSet load_models(const core::AppConfig& config, const std::string& models_dir);

}  // namespace sentinel::infer
