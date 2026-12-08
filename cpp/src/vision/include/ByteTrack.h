#pragma once
// Phase 3: multi-object tracker. Port of supervision 0.22.0 `sv.ByteTrack`
// (tracker/byte_tracker/core.py), the tracker the Python worker uses (one instance per camera).

#include <cstddef>
#include <memory>
#include <vector>

#include "Detection.h"
#include "KalmanFilter.h"

namespace sentinel::vision {

// Track-id counters. In supervision these are class-level, i.e. shared by every tracker in the
// process, so ids are unique across cameras. Share one instance between trackers to match.
class TrackIdSource {
 public:
  int next_internal() noexcept { return ++internal_; }
  int next_external() noexcept { return ++external_; }

 private:
  int internal_{0};
  int external_{0};
};

struct ByteTrackParams {
  double track_activation_threshold{0.25};
  int lost_track_buffer{30};
  double minimum_matching_threshold{0.8};
  int frame_rate{30};
  int minimum_consecutive_frames{1};
};

// One surviving detection and the id of the track it was matched to.
struct TrackedDetection {
  std::size_t detection_index;
  int tracker_id;
};

class ByteTrack {
 public:
  explicit ByteTrack(ByteTrackParams params,
                     std::shared_ptr<TrackIdSource> ids = std::make_shared<TrackIdSource>());
  ~ByteTrack();
  ByteTrack(ByteTrack&&) noexcept;
  ByteTrack& operator=(ByteTrack&&) noexcept;
  ByteTrack(const ByteTrack&) = delete;
  ByteTrack& operator=(const ByteTrack&) = delete;

  // Feeds one frame of detections; returns the detections that belong to a confirmed track,
  // in input order (the equivalent of `update_with_detections`).
  [[nodiscard]] std::vector<TrackedDetection> update(const std::vector<Detection>& detections);

  // Forgets all tracks and restarts frame counting (ids keep counting in the shared source).
  void reset();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace sentinel::vision
