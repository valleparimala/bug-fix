#pragma once
// Turns raw vehicle detections into tracked vehicles for each camera: keep vehicle classes, class-
// agnostic NMS, minimum-size gate, then a ByteTrack per camera (ports the first half of
// `callback`).

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ByteTrack.h"
#include "Config.h"
#include "Detection.h"
#include "IObjectDetector.h"
#include "ITextRecognizer.h"
#include "PipelineStats.h"

namespace sentinel::pipeline {

struct TrackedVehicle {
  vision::Detection detection;
  int tracker_id{0};
};

class VehicleTracker {
 public:
  VehicleTracker(const core::AppConfig& config, std::shared_ptr<PipelineStats> stats);

  // Empty when nothing survives the filters (the tracker is then not called, as in the Python
  // worker).
  [[nodiscard]] std::vector<TrackedVehicle> track(const std::string& camera_id,
                                                  const std::vector<infer::RawBox>& raw);

  // Drops the tracker of every camera for which `is_active` is false.
  void forget_inactive(const std::function<bool(const std::string&)>& is_active);

  // Cameras that currently own a tracker, sorted.
  [[nodiscard]] std::vector<std::string> cameras() const;

 private:
  double nms_threshold_;
  double min_box_w_;
  double min_box_h_;
  vision::ByteTrackParams params_;
  std::shared_ptr<PipelineStats> stats_;
  std::shared_ptr<vision::TrackIdSource> track_ids_;
  std::map<std::string, vision::ByteTrack> trackers_;
};

}  // namespace sentinel::pipeline
