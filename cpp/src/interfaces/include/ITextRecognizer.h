#pragma once
// Reads the text on a cropped plate image. Implemented by infer/OcrEngine.

#include <opencv2/core.hpp>

#include "InferenceTypes.h"

namespace sentinel::infer {

class ITextRecognizer {
 public:
  ITextRecognizer() = default;
  virtual ~ITextRecognizer() = default;
  ITextRecognizer(const ITextRecognizer&) = delete;
  ITextRecognizer& operator=(const ITextRecognizer&) = delete;
  ITextRecognizer(ITextRecognizer&&) = delete;
  ITextRecognizer& operator=(ITextRecognizer&&) = delete;

  // Throws InferenceError on failure.
  [[nodiscard]] virtual OcrResult recognize(const cv::Mat& bgr) = 0;
};

}  // namespace sentinel::infer
