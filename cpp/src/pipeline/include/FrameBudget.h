#pragma once
// Drops frames before they are decoded (ports `frame_drop_reason`): too old (MAX_FRAME_LAG_SEC),
// not every Nth frame of a camera (DETECT_EVERY_N_FRAMES), or too soon after the last processed one
// (TARGET_FPS). All limits default to "off".

#include <cstdint>
#include <map>
#include <optional>
#include <string>

#include "Config.h"

namespace sentinel::pipeline {

enum class DropReason : std::uint8_t { kLag, kStride, kFps };

[[nodiscard]] const char* drop_reason_name(DropReason r);

class FrameBudget {
 public:
  explicit FrameBudget(const core::AppConfig& cfg)
      : max_lag_(cfg.max_frame_lag_sec),
        every_n_(cfg.detect_every_n_frames),
        target_fps_(cfg.target_fps) {}

  // `timestamp`: when the frame was captured; `now`: current wall-clock time (both unix seconds).
  [[nodiscard]] std::optional<DropReason> drop_reason(const std::string& camera_id,
                                                      double timestamp, double now);

 private:
  double max_lag_;
  int every_n_;
  double target_fps_;
  std::map<std::string, long> frame_count_;
  std::map<std::string, double> last_processed_;
};

}  // namespace sentinel::pipeline
