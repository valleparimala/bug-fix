#pragma once
// Phase 4: PP-YOLOE detector wrapper. Ports `PaddleDetectionEngine.preprocess/predict`
// from demo_paddle.py. The model is exported WITHOUT its NMS (scripts/export_models.sh): inputs
// `image` + `scale_factor`, outputs boxes [1,N,4] and scores [1,C,N]; NMS runs in C++.

#include <memory>
#include <opencv2/core.hpp>
#include <vector>

#include "infer/InferenceModel.hpp"

namespace sentinel::infer {

struct RawBox {
  int x1{0};
  int y1{0};
  int x2{0};
  int y2{0};
  double conf{0.0};
  int cls_id{0};
};

// BGR frame -> model inputs: RGB, resized to target x target (bilinear), /255, CHW, plus
// scale_factor = [target/h, target/w]. Exposed for testing.
struct DetectorInputs {
  Tensor image;         // [1, 3, target, target]
  Tensor scale_factor;  // [1, 2]
};
[[nodiscard]] DetectorInputs preprocess_detector(const cv::Mat& bgr, int target_size);

class DetectorEngine {
 public:
  DetectorEngine(std::unique_ptr<IInferenceModel> model, int target_size);

  // Detections with confidence >= threshold, boxes clipped to the image and larger than 5 px,
  // in model order. Images smaller than 10 px on a side yield nothing.
  [[nodiscard]] std::vector<RawBox> predict(const cv::Mat& bgr, double threshold);

 private:
  std::unique_ptr<IInferenceModel> model_;
  int target_size_;
};

}  // namespace sentinel::infer
