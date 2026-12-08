#include "FrameBudget.h"

namespace sentinel::pipeline {

const char* drop_reason_name(DropReason r) {
  switch (r) {
    case DropReason::kLag:
      return "lag";
    case DropReason::kStride:
      return "stride";
    case DropReason::kFps:
      return "fps";
  }
  return "";
}

std::optional<DropReason> FrameBudget::drop_reason(const std::string& camera_id, double timestamp,
                                                   double now) {
  if (max_lag_ > 0.0 && now - timestamp > max_lag_) {
    return DropReason::kLag;
  }
  if (every_n_ > 1) {
    const long count = frame_count_[camera_id]++;
    if (count % every_n_ != 0) {
      return DropReason::kStride;
    }
  }
  if (target_fps_ > 0.0) {
    const auto it = last_processed_.find(camera_id);
    if (it != last_processed_.end() && now - it->second < 1.0 / target_fps_) {
      return DropReason::kFps;
    }
    last_processed_[camera_id] = now;
  }
  return std::nullopt;
}

}  // namespace sentinel::pipeline
