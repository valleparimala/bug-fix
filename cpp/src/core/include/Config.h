#pragma once
// Phase 1: typed configuration. Mirrors `AppConfig` in cpp/tests/golden/reference/demo_paddle.py
// (the former Python worker); variable names are the upper-case field names so existing env files
// keep working.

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
  double conf_vehicle{0.50};  // a NEW track needs this confidence (see track_detector_conf)
  double conf_plate{0.20};
  double ocr_min_conf{0.30};
  int min_ocr_text_len{3};

  // Inference engine
  int gpu_memory_mb{1000};
  int cpu_threads{4};
  std::string inference_backend{"auto"};  // auto | openvino | rknn
  int preprocess_target_size{640};
  int stage1_target_size{0};  // 0 = preprocess_target_size
  int stage2_target_size{0};  // 0 = preprocess_target_size
  std::string stage1_model_dir{"weights/stage1_vehicle"};
  std::string stage2_model_dir{"weights/stage2_plate"};

  // Detection post-processing
  double nms_threshold{0.3};
  int min_box_w{20};
  int min_box_h{20};

  // Vehicle/plate cropping
  double vehicle_crop_padding{0.10};
  // The plate box is widened by plate_crop_padding of its width on each side, and heightened by
  // plate_crop_padding_y of its height above and below, before the OCR reads it. PLATE_CROP_PADDING
  // alone sets both (the reference behaviour); PLATE_CROP_PADDING_Y then overrides the vertical
  // one. Measured on the gate clips: with the rows above and below the plate (bumper, grille) in
  // the crop the OCR read UP80FT7571 as UP80FI7571 and AP29BX2588 as AP29BX2586, and locked them.
  double plate_crop_padding{0.15};
  double plate_crop_padding_y{0.15};
  double tall_vehicle_area_threshold{0.35};
  double tall_vehicle_slice_ratio{0.50};

  // Plate candidate geometry gates
  double plate_min_aspect{1.20};
  double plate_max_aspect{8.0};
  double plate_max_area_ratio{0.20};
  double plate_suspicious_area_ratio{0.08};

  // ALPR trigger + plate voting
  int min_plate_pct_w{1};
  int min_plate_pct_h{1};
  double plate_lock_score{2.0};
  int category_buffer_size{15};

  // Stable-ID stitching
  double track_grace_sec{10.0};
  // A camera that delivers no frames for a while (the motion gate closes while a vehicle waits at a
  // barrier) does not age its vehicles by that silence, up to this many seconds; 0 = it does.
  double track_pause_credit_sec{0.0};
  double stitch_min_iou{0.30};
  double stitch_max_center_dist{0.15};

  // ByteTrack
  int bytetrack_lost_buffer{90};
  double bytetrack_min_matching_threshold{0.4};
  int bytetrack_frame_rate{5};
  // Lowest vehicle score handed to the tracker; 0 = CONF_VEHICLE. Below CONF_VEHICLE, ByteTrack
  // uses a box only to keep an existing track alive (its second, low-score association), never to
  // start one.
  double track_detector_conf{0.0};

  // Event publishing
  double new_track_maturity_sec{1.5};
  // Events carry only vehicles that have matured (or have a locked plate); one-frame noise tracks
  // are never published. false = the original behaviour (every box in the frame is sent).
  bool publish_mature_only{true};
  double event_heartbeat_seconds{0.0};  // 0 = disabled
  // A vehicle with no plate is reported only after its box centre has travelled this fraction of
  // the frame diagonal (a moving vehicle does; a booth or a parked ghost detection does not); 0 =
  // off.
  double event_min_travel{0.0};

  // Parked vehicles. A vehicle whose (smoothed) box centre stays within PARKED_MAX_MOVE of the
  // frame diagonal, or PARKED_MAX_MOVE_BOX of its own box diagonal (whichever is larger), for
  // PARKED_AFTER_SEC is parked: its plate is not read again once locked, an unlocked one gets at
  // most PARKED_OCR_MAX_ATTEMPTS plate attempts PARKED_OCR_INTERVAL_SEC apart, and its repeat event
  // comes every PARKED_HEARTBEAT_SECONDS. It is moving again once it leaves PARKED_RESUME_MOVE (of
  // the frame) and PARKED_RESUME_MOVE_BOX (of its box). PARKED_AFTER_SEC = 0 switches it off.
  double parked_after_sec{0.0};
  double parked_max_move{0.01};
  double parked_resume_move{0.03};
  double parked_max_move_box{0.10};
  double parked_resume_move_box{0.30};
  double parked_ocr_interval_sec{10.0};
  int parked_ocr_max_attempts{6};
  double parked_heartbeat_seconds{0.0};  // 0 = the normal EVENT_HEARTBEAT_SECONDS

  // OCR budget (defaults = OCR on every frame, no crop gates)
  int ocr_every_n_frames{1};
  int ocr_after_lock_every_n{1};   // 0 = stop OCR once a plate is locked
  int ocr_max_reads_per_track{0};  // 0 = unlimited
  int ocr_min_crop_w{0};
  int ocr_min_crop_h{0};
  double ocr_min_sharpness{0.0};  // Laplacian variance; 0 = disabled
  // The size and sharpness gates above judge the plate box padded by this much of its width and
  // height on every side, whatever PLATE_CROP_PADDING(_Y) hands the OCR; < 0 = they judge the OCR's
  // own crop. Both gates were tuned on 0.15 crops: the tighter OCR crop (0.05 / 0) is smaller and,
  // brought to the OCR's 48 px height, less sharp, so the same plate failed them (DL9CAN9638 on
  // the flyover clip stopped locking).
  double ocr_gate_crop_padding{-1.0};
  int ocr_cpu_threads{0};  // 0 = backend default (cpu_threads)

  // Plate validation / correction
  std::string plate_regex{R"(^[A-Z]{2}[0-9]{1,2}[A-Z]{1,3}[0-9]{4}$)"};
  bool plate_positional_fix{true};
  bool plate_allow_bh{false};
  // Also read plates with a 1-digit district (DL1CAB1234), but only for the state codes listed
  // (comma-separated). Measured: offered to every state, the 1-digit layout turns a misread such as
  // UP8OFI7571 (UP80FT7571) into UP-8-OFI-7571 with no corrections and wins; Delhi is the issuer.
  bool plate_one_digit_district{false};
  std::string plate_one_digit_district_states{"DL"};
  // A plate crop narrower than this (width / height) may be a two-line plate: when its single-line
  // reading is not a valid plate it is also read as its two lines (cut at the gap between them)
  // joined, and the join is used when it is a valid plate. 0 = off.
  double plate_two_line_max_aspect{0.0};
  bool plate_validate_state_code{false};
  int plate_max_trim{2};
  double plate_edit_penalty{1.0};  // vote weight multiplier per corrected / trimmed character

  // Plate locking
  int plate_min_agreeing_reads{1};
  // When the exact vote has stalled (this many reads were valid plates and none repeated enough
  // to lock), lock the valid plate closest to all of the vehicle's reads (PlateConsensus) under
  // alpr::consensus_lockable: this many reads within 2 edits of it, PLATE_MIN_AGREEING_READS reads
  // within 1 edit of it reaching PLATE_LOCK_SCORE, and its cost at least PLATE_CONSENSUS_MARGIN
  // below the next candidate's (a lone candidate needs every read behind it). 0 = off.
  int plate_consensus_min_reads{0};
  double plate_consensus_margin{1.0};
  // Plate-detector budget of an unlocked vehicle (OcrBudget.h: plate_attempt_due). 0 = off.
  int plate_attempts_budget{0};
  int plate_attempts_slow_every_n{5};
  double plate_attempts_reset_growth{1.5};
  double plate_relock_ratio{0.0};  // 0 = locks are permanent

  // Stitch gates (defaults accept anything passing the IoU / distance gates)
  double stitch_min_score{-1.0};
  bool stitch_exclude_live{false};
  bool stitch_split_on_plate_conflict{false};
  int stitch_conflict_min_edits{3};

  // Frame budget
  int detect_every_n_frames{1};
  double target_fps{0.0};         // 0 = disabled
  double max_frame_lag_sec{0.0};  // 0 = disabled

  // Logging
  double stats_log_interval_sec{1.0};  // 0 = disabled

  [[nodiscard]] int vehicle_target_size() const {
    return stage1_target_size > 0 ? stage1_target_size : preprocess_target_size;
  }
  [[nodiscard]] int plate_target_size() const {
    return stage2_target_size > 0 ? stage2_target_size : preprocess_target_size;
  }

  // Reads every field from `lookup` (upper-case name), keeping defaults for unset ones.
  // Throws ConfigError on a missing required value, unparsable value or out-of-range value.
  static AppConfig from_env(const EnvLookup& lookup);

  // Lookup backed by the real process environment.
  static EnvLookup process_env();

  // Human-readable dump for start-up logging; secrets are redacted.
  [[nodiscard]] std::string describe() const;
};

}  // namespace sentinel::core
