#include "MotionGate.h"

#include <algorithm>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

namespace sentinel::ingest {

MotionGate::MotionGate(MotionGateParams params) : params_(params) {
  if (params_.analysis_width < 8) {
    throw std::invalid_argument("analysis_width must be >= 8");
  }
  if (params_.background_rate <= 0.0 || params_.background_rate > 1.0) {
    throw std::invalid_argument("background_rate must be in (0, 1]");
  }
}

void MotionGate::reset() {
  background_.release();
  frames_seen_ = 0;
  last_motion_ = -1e18;
}

MotionDecision MotionGate::update(const cv::Mat& bgr, double now_seconds) {
  if (bgr.empty() || bgr.type() != CV_8UC3) {
    throw std::invalid_argument("MotionGate needs an 8-bit BGR image");
  }

  const double scale = static_cast<double>(params_.analysis_width) / bgr.cols;
  const int h = std::max(1, static_cast<int>(bgr.rows * scale));
  // INTER_AREA averages whole blocks of pixels, which already suppresses sensor noise.
  cv::resize(bgr, small_, cv::Size(params_.analysis_width, h), 0, 0, cv::INTER_AREA);
  cv::cvtColor(small_, grey_, cv::COLOR_BGR2GRAY);
  grey_.convertTo(current_, CV_32F);

  MotionDecision decision;
  ++frames_seen_;
  if (background_.empty() || background_.size() != current_.size()) {
    current_.copyTo(background_);
    decision.pass = true;  // nothing to compare against yet
    return decision;
  }

  cv::absdiff(current_, background_, diff_);
  cv::threshold(diff_, changed_mask_, params_.pixel_threshold, 255, cv::THRESH_BINARY);
  decision.changed =
      static_cast<double>(cv::countNonZero(changed_mask_)) / static_cast<double>(current_.total());
  decision.motion = decision.changed >= params_.min_changed_fraction;
  cv::accumulateWeighted(current_, background_, params_.background_rate);

  if (decision.motion) {
    last_motion_ = now_seconds;
  }
  const bool warming_up = frames_seen_ <= params_.warmup_frames;
  decision.pass =
      decision.motion || warming_up || (now_seconds - last_motion_) <= params_.hold_seconds;
  return decision;
}

}  // namespace sentinel::ingest
