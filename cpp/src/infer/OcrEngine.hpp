#pragma once
// Phase 4: PaddleOCR (PP-OCRv4 English) recognition-only wrapper: crop -> text + confidence.
// Ports the rec path of `PaddleOCR.ocr(img, det=False, rec=True, cls=False)` used by the worker.

#include <memory>
#include <opencv2/core.hpp>
#include <string>
#include <vector>

#include "infer/InferenceModel.hpp"

namespace sentinel::infer {

struct OcrResult {
  std::string text;
  double conf{0.0};  // mean probability of the kept characters, 0 when nothing was read
};

// Greedy CTC decode of probabilities shaped [1, T, C] (blank = index 0). Exposed for testing.
[[nodiscard]] OcrResult ctc_decode(const Tensor& probs, const std::vector<std::string>& charset);

// Resize to height 48 (width by aspect, at least 320), normalise to [-1, 1], zero-pad on the right.
// `fixed_width` > 0 pins the output width (models with static shapes, e.g. RKNN: 320).
[[nodiscard]] Tensor preprocess_ocr(const cv::Mat& bgr, int fixed_width = 0);

class OcrEngine {
 public:
  // `dict_path`: one character per line (PaddleOCR en_dict.txt). The decoder charset is
  // ["blank"] + dictionary + [" "], exactly as PaddleOCR builds it with use_space_char=True.
  // A model with static input shapes (NPU) automatically gets the standard 3x48x320 input.
  OcrEngine(std::unique_ptr<IInferenceModel> model, const std::string& dict_path);

  [[nodiscard]] OcrResult recognize(const cv::Mat& bgr);

 private:
  std::unique_ptr<IInferenceModel> model_;
  std::vector<std::string> charset_;
  bool static_shapes_{false};
};

}  // namespace sentinel::infer
