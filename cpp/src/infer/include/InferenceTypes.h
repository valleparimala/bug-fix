#pragma once
// Plain results of the model engines (what IObjectDetector / ITextRecognizer return).

#include <string>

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

}  // namespace sentinel::infer
