#pragma once
// Phase 5: the per-frame ALPR pipeline - the C++ equivalent of `callback` +
// `process_cascaded_alpr` in demo_paddle.py, minus the message-broker plumbing.
//
//   frame -> vehicle detector -> class filter -> NMS + size gate -> ByteTrack (per camera)
//         -> stable vehicle ids -> [crop -> plate detector -> plate choice -> OCR -> voting]
//         -> debounced publish decision
//
// Single-threaded by design: one pipeline instance per worker thread / set of cameras.

#include <functional>
#include <list>
#include <map>
#include <memory>
#include <opencv2/core.hpp>
#include <optional>
#include <string>
#include <vector>

#include "alpr/PlateText.hpp"
#include "alpr/VehicleRegistry.hpp"
#include "core/Config.hpp"
#include "events/EventJson.hpp"
#include "infer/DetectorEngine.hpp"
#include "infer/OcrEngine.hpp"
#include "pipeline/PipelineStats.hpp"
#include "vision/ByteTrack.hpp"

namespace sentinel::pipeline {

struct FrameResult {
  std::vector<events::VehicleDetection> detections;
  std::vector<std::string> situations;  // distinct categories, first-seen order
  bool publish{false};                  // true when an event should be sent for this frame
};

class AlprPipeline {
 public:
  using Clock = std::function<double()>;  // seconds; read once per frame, after vehicle detection

  AlprPipeline(core::AppConfig config, std::unique_ptr<infer::DetectorEngine> vehicle_detector,
               std::unique_ptr<infer::DetectorEngine> plate_detector,
               std::unique_ptr<infer::OcrEngine> ocr, alpr::VehicleRegistry::IdSuffixGenerator ids,
               Clock clock);

  // The registry keeps a reference to this object's config, so it must not move.
  AlprPipeline(const AlprPipeline&) = delete;
  AlprPipeline& operator=(const AlprPipeline&) = delete;
  AlprPipeline(AlprPipeline&&) = delete;
  AlprPipeline& operator=(AlprPipeline&&) = delete;
  ~AlprPipeline() = default;

  // Processes one decoded BGR frame of `camera_id`.
  [[nodiscard]] FrameResult process(const std::string& camera_id, const cv::Mat& frame);

  // Read-only views for diagnostics and tests.
  [[nodiscard]] const std::list<alpr::VehicleState>& vehicles() const noexcept {
    return registry_.states();
  }
  [[nodiscard]] std::vector<std::string> tracker_cameras() const;
  [[nodiscard]] std::size_t ocr_failures() const noexcept { return ocr_failures_; }
  [[nodiscard]] const std::shared_ptr<PipelineStats>& stats() const noexcept { return stats_; }

 private:
  [[nodiscard]] FrameResult process_frame(const std::string& camera_id, const cv::Mat& frame);
  void run_alpr(const cv::Mat& frame, const alpr::IntBox& vehicle, alpr::VehicleState& state);

  core::AppConfig config_;
  std::unique_ptr<infer::DetectorEngine> vehicle_detector_;
  std::unique_ptr<infer::DetectorEngine> plate_detector_;
  std::unique_ptr<infer::OcrEngine> ocr_;
  Clock clock_;
  std::shared_ptr<vision::TrackIdSource> track_ids_;
  alpr::VehicleRegistry registry_;
  std::map<std::string, vision::ByteTrack> trackers_;
  std::size_t ocr_failures_{0};
  alpr::PlateRules rules_;
  std::shared_ptr<PipelineStats> stats_;
};

}  // namespace sentinel::pipeline
