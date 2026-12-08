#pragma once
// The dashboard live view. Implemented by edge/FramePreview.

#include <opencv2/core.hpp>
#include <string>

namespace sentinel::edge {

class IFramePreview {
 public:
  IFramePreview() = default;
  virtual ~IFramePreview() = default;
  IFramePreview(const IFramePreview&) = delete;
  IFramePreview& operator=(const IFramePreview&) = delete;
  IFramePreview(IFramePreview&&) = delete;
  IFramePreview& operator=(IFramePreview&&) = delete;

  // Non-blocking and thread-safe; may be called for every decoded frame (it throttles itself).
  virtual void offer(const std::string& camera_id, const cv::Mat& bgr) = 0;
};

}  // namespace sentinel::edge
