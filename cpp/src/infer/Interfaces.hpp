#pragma once
// What the pipeline needs from the models, as small interfaces (dependency inversion): the pipeline
// is written against these, DetectorEngine / OcrEngine implement them on top of any
// IInferenceModel backend, and tests plug in fakes.

#include <opencv2/core.hpp>
#include <string>
#include <vector>

namespace sentinel::infer {

struct RawBox {
  int x1{0};
  int y1{0};
  int x2{0};
  int y2{0};
  double conf{0.0};
  int cls_id{0};
};

struct OcrResult {
  std::string text;
  double conf{0.0};  // mean probability of the kept characters, 0 when nothing was read
};

// Finds objects in a BGR image.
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

// Reads the text on a cropped plate image.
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
