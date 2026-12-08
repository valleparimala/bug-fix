#pragma once
// Phase 6: cheap pixel-delta motion gate in front of the neural network (architecture brief:
// "static frames are dropped instantly before reaching the deep-learning layer").
//
// Frames are shrunk to a small grey image and compared with a slowly adapting background. A frame
// passes when enough pixels changed, and for `hold_seconds` afterwards so trackers see an
// uninterrupted sequence while something is moving.

#include <opencv2/core.hpp>

namespace sentinel::ingest {

struct MotionGateParams {
  int analysis_width{160};             // frames are shrunk to this width for the comparison
  int pixel_threshold{25};             // grey-level change (0-255) that counts as "changed"
  double min_changed_fraction{0.004};  // share of pixels that must change to count as motion
  double background_rate{0.05};        // running-average speed of the background model
  double hold_seconds{2.0};            // keep passing frames this long after motion stops
  int warmup_frames{2};                // frames always passed while the background initialises
};

struct MotionDecision {
  bool pass{true};      // send this frame to inference
  bool motion{false};   // motion detected in this very frame
  double changed{0.0};  // fraction of changed pixels, 0..1
};

// One gate per camera. Not thread-safe.
class MotionGate {
 public:
  explicit MotionGate(MotionGateParams params = {});

  // `now_seconds` is the frame's time (any monotonic clock, same one for every call).
  MotionDecision update(const cv::Mat& bgr, double now_seconds);

  // Forgets the background (e.g. after a reconnect); the next frames count as warm-up again.
  void reset();

 private:
  MotionGateParams params_;
  cv::Mat background_;  // CV_32F, analysis size
  // Scratch images reused on every frame (same size each time), so update() does not allocate.
  cv::Mat small_;
  cv::Mat grey_;
  cv::Mat current_;
  cv::Mat diff_;
  cv::Mat changed_mask_;
  int frames_seen_{0};
  double last_motion_{-1e18};
};

}  // namespace sentinel::ingest
