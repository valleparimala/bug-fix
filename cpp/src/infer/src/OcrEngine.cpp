#include "OcrEngine.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <opencv2/imgproc.hpp>
#include <utility>

namespace sentinel::infer {
namespace {

constexpr int kImgH = 48;
constexpr int kBaseW = 320;

}  // namespace

Tensor preprocess_ocr(const cv::Mat& bgr, int fixed_width) {
  if (bgr.empty() || bgr.type() != CV_8UC3) {
    throw InferenceError("OCR input must be a non-empty 8-bit BGR image");
  }
  // max_wh_ratio = max(320/48, w/h); padded width = int(48 * max_wh_ratio)
  const double ratio = static_cast<double>(bgr.cols) / static_cast<double>(bgr.rows);
  const double max_wh_ratio = std::max(static_cast<double>(kBaseW) / kImgH, ratio);
  // fixed_width > 0 (NPU models with a static shape): always that wide, wider plates are squeezed.
  const int img_w = fixed_width > 0 ? fixed_width : static_cast<int>(kImgH * max_wh_ratio);
  const int resized_w = std::min(static_cast<int>(std::ceil(kImgH * ratio)), img_w);

  cv::Mat resized;
  cv::resize(bgr, resized, cv::Size(resized_w, kImgH), 0, 0, cv::INTER_LINEAR);

  Tensor t;
  const auto w = static_cast<std::size_t>(img_w);
  const auto h = static_cast<std::size_t>(kImgH);
  t.shape = {1, 3, h, w};
  t.data.assign(3 * h * w, 0.0F);  // zero padding on the right
  for (int c = 0; c < 3; ++c) {
    const std::size_t plane = static_cast<std::size_t>(c) * h * w;  // offset of this channel
    for (int y = 0; y < kImgH; ++y) {
      for (int x = 0; x < resized_w; ++x) {
        const float v = static_cast<float>(resized.at<cv::Vec3b>(y, x)[c]) /
                        255.0F;  // BGR order is kept, as PaddleOCR does
        t.data[plane + static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)] =
            (v - 0.5F) / 0.5F;
      }
    }
  }
  return t;
}

OcrResult ctc_decode(const Tensor& probs, const std::vector<std::string>& charset) {
  OcrResult out;
  if (probs.shape.size() != 3 || probs.shape[0] != 1) {
    return out;
  }
  const std::size_t steps = probs.shape[1];
  const std::size_t classes = probs.shape[2];

  std::size_t prev = classes;  // impossible index so the first step is never a "repeat"
  double sum = 0.0;
  int kept = 0;
  for (std::size_t t = 0; t < steps; ++t) {
    const std::size_t row = t * classes;  // this time step in the [1, T, C] probabilities
    std::size_t best = 0;
    for (std::size_t c = 1; c < classes; ++c) {
      if (probs.data[row + c] > probs.data[row + best]) {
        best = c;
      }
    }
    const bool is_repeat = (t > 0 && best == prev);
    prev = best;
    if (best == 0 || is_repeat) {
      continue;  // blank or collapsed duplicate
    }
    if (best < charset.size()) {
      out.text += charset[best];
    }
    sum += static_cast<double>(probs.data[row + best]);
    ++kept;
  }
  out.conf = kept > 0 ? sum / kept : 0.0;
  return out;
}

OcrEngine::OcrEngine(std::unique_ptr<IInferenceModel> model, const std::string& dict_path)
    : model_(std::move(model)), static_shapes_(model_ && model_->has_static_input_shapes()) {
  if (!model_) {
    throw InferenceError("OcrEngine needs a model");
  }
  std::ifstream in(dict_path);
  if (!in) {
    throw InferenceError("character dictionary not found: " + dict_path);
  }
  charset_.emplace_back("blank");
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
      line.pop_back();
    }
    charset_.push_back(line);
  }
  charset_.emplace_back(" ");  // use_space_char
}

OcrResult OcrEngine::recognize(const cv::Mat& bgr) {
  const std::vector<Tensor> outputs =
      model_->run({{"x", preprocess_ocr(bgr, static_shapes_ ? kBaseW : 0)}});
  if (outputs.empty()) {
    throw InferenceError("OCR model produced no outputs");
  }
  return ctc_decode(outputs.front(), charset_);
}

}  // namespace sentinel::infer
