#pragma once
// What the services need from the frame pipeline: "analyse this frame of this camera". The edge
// service depends on this, not on the concrete AlprPipeline, so it can be tested with a trivial
// fake and the analysis can change without touching the camera and threading code.

#include <opencv2/core.hpp>
#include <string>

#include "FrameResult.h"

namespace sentinel::pipeline {

class IFrameAnalyzer {
 public:
  IFrameAnalyzer() = default;
  virtual ~IFrameAnalyzer() = default;
  IFrameAnalyzer(const IFrameAnalyzer&) = delete;
  IFrameAnalyzer& operator=(const IFrameAnalyzer&) = delete;
  IFrameAnalyzer(IFrameAnalyzer&&) = delete;
  IFrameAnalyzer& operator=(IFrameAnalyzer&&) = delete;

  // Processes one decoded BGR frame of `camera_id`. `detail` is the same picture at a higher
  // resolution (empty = none): the vehicles are found on `frame`, the plate is read from `detail`.
  // Not thread-safe.
  [[nodiscard]] virtual FrameResult process(const std::string& camera_id, const cv::Mat& frame,
                                            const cv::Mat& detail) = 0;

  // A frame without a detail picture.
  [[nodiscard]] FrameResult process(const std::string& camera_id, const cv::Mat& frame) {
    return process(camera_id, frame, cv::Mat());
  }
};

}  // namespace sentinel::pipeline
