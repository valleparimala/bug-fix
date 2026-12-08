#include "VehicleTracker.h"

#include <iterator>
#include <utility>

#include "Nms.h"
#include "VehicleClasses.h"

namespace sentinel::pipeline {

VehicleTracker::VehicleTracker(const core::AppConfig& config, std::shared_ptr<PipelineStats> stats)
    : nms_threshold_(config.nms_threshold),
      min_box_w_(static_cast<double>(config.min_box_w)),
      min_box_h_(static_cast<double>(config.min_box_h)),
      stats_(std::move(stats)),
      track_ids_(std::make_shared<vision::TrackIdSource>()) {
  params_.track_activation_threshold = config.conf_vehicle;
  params_.lost_track_buffer = config.bytetrack_lost_buffer;
  params_.minimum_matching_threshold = config.bytetrack_min_matching_threshold;
  params_.frame_rate = config.bytetrack_frame_rate;
}

std::vector<TrackedVehicle> VehicleTracker::track(const std::string& camera_id,
                                                  const std::vector<infer::RawBox>& raw) {
  std::vector<vision::Detection> candidates;
  for (const infer::RawBox& b : raw) {
    if (vehicle_class_name(b.cls_id) == nullptr) {
      continue;
    }
    candidates.push_back({{static_cast<double>(b.x1), static_cast<double>(b.y1),
                           static_cast<double>(b.x2), static_cast<double>(b.y2)},
                          b.conf,
                          b.cls_id});
  }
  if (candidates.empty()) {
    return {};
  }

  const std::vector<std::size_t> kept = vision::nms_class_agnostic(candidates, nms_threshold_);
  const std::vector<std::size_t> valid =
      vision::filter_min_size(candidates, kept, min_box_w_, min_box_h_);
  if (valid.empty()) {
    return {};
  }
  std::vector<vision::Detection> detections;
  detections.reserve(valid.size());
  for (const std::size_t i : valid) {
    detections.push_back(candidates[i]);
  }

  auto tracker = trackers_.find(camera_id);
  if (tracker == trackers_.end()) {
    tracker = trackers_.emplace(camera_id, vision::ByteTrack(params_, track_ids_)).first;
  }

  std::vector<vision::TrackedDetection> tracked;
  {
    const auto timer = stats_->timer("track");
    tracked = tracker->second.update(detections);
  }
  std::vector<TrackedVehicle> out;
  out.reserve(tracked.size());
  for (const vision::TrackedDetection& t : tracked) {
    out.push_back({detections[t.detection_index], t.tracker_id});
  }
  return out;
}

void VehicleTracker::forget_inactive(const std::function<bool(const std::string&)>& is_active) {
  for (auto it = trackers_.begin(); it != trackers_.end();) {
    it = is_active(it->first) ? std::next(it) : trackers_.erase(it);
  }
}

std::vector<std::string> VehicleTracker::cameras() const {
  std::vector<std::string> cams;
  cams.reserve(trackers_.size());
  for (const auto& entry : trackers_) {
    cams.push_back(entry.first);  // std::map: sorted
  }
  return cams;
}

}  // namespace sentinel::pipeline
