#pragma once
// Phase 1: typed configuration. Mirrors `AppConfig` in internal/inference/demo_paddle.py;
// variable names are the upper-case field names so existing env files keep working.

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace sentinel::core {

class ConfigError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Looks up an environment variable; returns nullopt when unset. Injectable for tests.
using EnvLookup = std::function<std::optional<std::string>(std::string_view)>;

struct AppConfig {
  std::string rabbitmq_url;  // required, no default
  std::string rabbitmq_exchange{"sentinel"};
  std::string rabbitmq_frames_queue{"inference.frames"};

  // Model confidence thresholds
  bool use_gpu{false};
  double conf_vehicle{0.50};
  double conf_plate{0.20};
  double ocr_min_conf{0.30};
  int min_ocr_text_len{3};

  // Inference engine
  int gpu_memory_mb{1000};
  int cpu_threads{4};
  std::string inference_backend{"auto"};  // auto | openvino | rknn
  int preprocess_target_size{640};
  std::string stage1_model_dir{"weights/stage1_vehicle"};
  std::string stage2_model_dir{"weights/stage2_plate"};

  // Detection post-processing
  double nms_threshold{0.3};
  int min_box_w{40};
  int min_box_h{40};

  // Vehicle/plate cropping
  double vehicle_crop_padding{0.10};
  double plate_crop_padding{0.15};
  double tall_vehicle_area_threshold{0.35};
  double tall_vehicle_slice_ratio{0.50};

  // Plate candidate geometry gates
  double plate_min_aspect{1.20};
  double plate_max_aspect{8.0};
  double plate_max_area_ratio{0.20};
  double plate_suspicious_area_ratio{0.08};

  // ALPR trigger + plate voting
  int min_plate_pct_w{3};
  int min_plate_pct_h{3};
  double plate_lock_score{2.0};
  int category_buffer_size{15};

  // Stable-ID stitching
  double track_grace_sec{10.0};
  double stitch_min_iou{0.30};
  double stitch_max_center_dist{0.15};

  // ByteTrack
  int bytetrack_lost_buffer{90};
  double bytetrack_min_matching_threshold{0.4};
  int bytetrack_frame_rate{5};

  // Event publishing
  double new_track_maturity_sec{1.5};
  double event_heartbeat_seconds{0.0};  // 0 = disabled

  // Reads every field from `lookup` (upper-case name), keeping defaults for unset ones.
  // Throws ConfigError on a missing required value, unparsable value or out-of-range value.
  static AppConfig from_env(const EnvLookup& lookup);

  // Lookup backed by the real process environment.
  static EnvLookup process_env();

  // Human-readable dump for start-up logging; secrets are redacted.
  [[nodiscard]] std::string describe() const;
};

}  // namespace sentinel::core
