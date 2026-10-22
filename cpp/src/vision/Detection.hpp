#pragma once
// Phase 3: a single detector output (pixel xyxy box, confidence, class id).

#include "vision/Geometry.hpp"

namespace sentinel::vision {

struct Detection {
  Box box;
  double conf{0.0};
  int class_id{0};
};

}  // namespace sentinel::vision
