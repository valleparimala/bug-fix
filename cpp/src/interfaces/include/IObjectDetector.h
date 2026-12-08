#pragma once
// Finds objects in a BGR image. Implemented by infer/DetectorEngine on any IInferenceModel backend;
// the pipeline depends only on this, so tests plug in fakes.

#include <opencv2/core.hpp>
#include <vector>

#include "InferenceTypes.h"

namespace sentinel::infer {

class IObjectDetector {
 public:
  IObjectDetector() = default;
  virtual ~IObjectDetector() = default;
  IObjectDetector(const IObjectDetector&) = delete;
  IObjectDetector& operator=(const IObjectDetector&) = delete;
  IObjectDetector(IObjectDetector&&) = delete;
  IObjectDetector& operator=(IObjectDetector&&) = delete;

  // Detections with confidence >= threshold, in model order. Throws InferenceError on failure.
  [[nodiscard]] virtual std::vector<RawBox> predict(const cv::Mat& bgr, double threshold) = 0;
};

}  // namespace sentinel::infer
