#include "DetectorEngine.h"

#include <algorithm>
#include <opencv2/imgproc.hpp>
#include <utility>

#include "MulticlassNms.h"

namespace sentinel::infer {

DetectorInputs preprocess_detector(const cv::Mat& bgr, int target_size) {
  if (bgr.empty() || bgr.type() != CV_8UC3) {
    throw InferenceError("detector input must be a non-empty 8-bit BGR image");
  }
  const auto t = static_cast<std::size_t>(target_size);

  cv::Mat rgb;
  cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
  cv::Mat resized;
  cv::resize(rgb, resized, cv::Size(target_size, target_size), 0, 0, cv::INTER_LINEAR);

  DetectorInputs in;
  in.image.shape = {1, 3, t, t};
  in.image.data.resize(3 * t * t);
  for (int c = 0; c < 3; ++c) {
    const std::size_t plane = static_cast<std::size_t>(c) * t * t;  // offset of this channel
    for (int y = 0; y < target_size; ++y) {
      for (int x = 0; x < target_size; ++x) {
        in.image.data[plane + static_cast<std::size_t>(y) * t + static_cast<std::size_t>(x)] =
            static_cast<float>(resized.at<cv::Vec3b>(y, x)[c]) / 255.0F;
      }
    }
  }

  in.scale_factor.shape = {1, 2};
  in.scale_factor.data = {static_cast<float>(static_cast<double>(target_size) / bgr.rows),
                          static_cast<float>(static_cast<double>(target_size) / bgr.cols)};
  return in;
}

DetectorEngine::DetectorEngine(std::unique_ptr<IInferenceModel> model, int target_size)
    : model_(std::move(model)), target_size_(target_size) {
  if (!model_) {
    throw InferenceError("DetectorEngine needs a model");
  }
}

std::vector<RawBox> DetectorEngine::predict(const cv::Mat& bgr, double threshold) {
  std::vector<RawBox> results;
  if (bgr.empty() || bgr.rows < 10 || bgr.cols < 10) {
    return results;
  }

  DetectorInputs in = preprocess_detector(bgr, target_size_);
  const std::vector<Tensor> outputs =
      model_->run({{"image", std::move(in.image)}, {"scale_factor", std::move(in.scale_factor)}});
  // The exported graph ends before NMS: outputs are boxes [1, N, 4] (already in source-image
  // pixels) and class scores [1, C, N].
  if (outputs.size() < 2) {
    throw InferenceError("detector must output boxes and scores");
  }
  const Tensor& boxes = outputs[0];
  const Tensor& scores = outputs[1];
  if (boxes.shape.size() != 3 || boxes.shape[2] != 4 || scores.shape.size() != 3 ||
      scores.shape[2] != boxes.shape[1]) {
    throw InferenceError("unexpected detector output shapes");
  }

  const int w = bgr.cols;
  const int h = bgr.rows;
  for (const vision::ClassBox& d :
       vision::multiclass_nms(boxes.data, scores.data, boxes.shape[1], scores.shape[1])) {
    if (d.score < threshold) {
      continue;
    }
    const int x1 = std::clamp(static_cast<int>(d.box.x1), 0, w);
    const int y1 = std::clamp(static_cast<int>(d.box.y1), 0, h);
    const int x2 = std::clamp(static_cast<int>(d.box.x2), 0, w);
    const int y2 = std::clamp(static_cast<int>(d.box.y2), 0, h);
    if ((x2 - x1) > 5 && (y2 - y1) > 5) {
      results.push_back({x1, y1, x2, y2, d.score, d.cls});
    }
  }
  return results;
}

}  // namespace sentinel::infer
