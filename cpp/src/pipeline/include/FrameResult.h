#pragma once
// What the frame pipeline returns for one frame (see interfaces/IFrameAnalyzer.h).

#include <string>
#include <vector>

#include "EventJson.h"

namespace sentinel::pipeline {

struct FrameResult {
  std::vector<events::VehicleDetection> detections;
  std::vector<std::string> situations;  // distinct categories, first-seen order
  bool publish{false};                  // true when an event should be sent for this frame
};

}  // namespace sentinel::pipeline
