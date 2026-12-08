#pragma once
// The per-frame ALPR pipeline - the C++ equivalent of `callback` in demo_paddle.py, minus the
// message-broker plumbing. It only orchestrates; each step lives in its own class:
//
//   frame -> IObjectDetector (vehicles) -> VehicleTracker (class filter, NMS, size gate, ByteTrack)
//         -> VehicleRegistry (stable ids) -> ParkedDetector (parked vehicles skip plate reads)
//         -> PlateReader (plate detector, OCR, rules, voting)
//         -> debounced publish decision (EventGate; parked vehicles use the slower keep-alive)
//
// Single-threaded by design: one pipeline instance per worker thread / set of cameras.

#include <functional>
#include <list>
#include <map>
#include <memory>
#include <opencv2/core.hpp>
#include <string>
#include <vector>

#include "BackendRegistry.h"
#include "Config.h"
#include "EventJson.h"
#include "Geometry.h"
#include "IFrameAnalyzer.h"
#include "IObjectDetector.h"
#include "ITextRecognizer.h"
#include "ParkedDetector.h"
#include "PipelineStats.h"
#include "PlateReader.h"
#include "VehicleRegistry.h"
#include "VehicleTracker.h"

namespace sentinel::pipeline {

class AlprPipeline final : public IFrameAnalyzer {
 public:
  using Clock = std::function<double()>;  // seconds; read once per frame, after vehicle detection

  // `stats` is optional: a pipeline-private one is created when it is null (the Worker passes the
  // pipeline's own stats to its frame budget through stats()).
  AlprPipeline(core::AppConfig config, std::unique_ptr<infer::IObjectDetector> vehicle_detector,
               std::unique_ptr<infer::IObjectDetector> plate_detector,
               std::unique_ptr<infer::ITextRecognizer> recognizer,
               alpr::VehicleRegistry::IdSuffixGenerator ids, Clock clock,
               std::shared_ptr<PipelineStats> stats = nullptr);

  // The registry and the plate reader keep references to this object's config: it must not move.
  AlprPipeline(const AlprPipeline&) = delete;
  AlprPipeline& operator=(const AlprPipeline&) = delete;
  AlprPipeline(AlprPipeline&&) = delete;
  AlprPipeline& operator=(AlprPipeline&&) = delete;
  ~AlprPipeline() override = default;

  // Processes one decoded BGR frame of `camera_id`; the plate is cropped from `detail` when given.
  using IFrameAnalyzer::process;  // the two-argument form: a frame without a detail picture
  [[nodiscard]] FrameResult process(const std::string& camera_id, const cv::Mat& frame,
                                    const cv::Mat& detail) override;

  // Read-only views for diagnostics and tests.
  [[nodiscard]] const std::list<alpr::VehicleState>& vehicles() const noexcept {
    return registry_.states();
  }
  [[nodiscard]] std::vector<std::string> tracker_cameras() const { return tracker_.cameras(); }
  [[nodiscard]] std::size_t ocr_failures() const noexcept { return reader_.ocr_failures(); }
  [[nodiscard]] const std::shared_ptr<PipelineStats>& stats() const noexcept { return stats_; }

 private:
  [[nodiscard]] FrameResult process_frame(const std::string& camera_id, const cv::Mat& frame,
                                          const cv::Mat& detail);
  [[nodiscard]] alpr::VehicleState& update_vehicle(const cv::Mat& frame, const cv::Mat& detail,
                                                   const std::string& camera_id,
                                                   const TrackedVehicle& tracked,
                                                   const std::vector<int>& live_track_ids,
                                                   double now, const alpr::IntBox& box,
                                                   const vision::PctBox& pct);
  void decide_publish(FrameResult& result, double now);
  void note_frame_time(const std::string& camera_id, double now);
  void log_parking(alpr::ParkedDetector::Change change, const alpr::VehicleState& state,
                   double now) const;

  core::AppConfig config_;
  std::unique_ptr<infer::IObjectDetector> vehicle_detector_;
  Clock clock_;
  std::shared_ptr<PipelineStats> stats_;
  VehicleTracker tracker_;
  alpr::VehicleRegistry registry_;
  PlateReader reader_;
  alpr::ParkedDetector parked_;                  // parked vehicles: no plate reads, slow events
  std::map<std::string, double> last_frame_at_;  // per camera: when its previous frame arrived
};

}  // namespace sentinel::pipeline
