#include "Config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>
#include <sstream>
#include <utility>

#include "EnvReader.h"

namespace sentinel::core {
namespace {

bool is_blank(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c) != 0; });
}

void require(bool ok, const std::string& message) {
  if (!ok) {
    throw ConfigError(message);
  }
}

void validate(const AppConfig& c) {
  const auto unit = [](double v) { return v >= 0.0 && v <= 1.0; };
  require(unit(c.conf_vehicle), "CONF_VEHICLE must be within [0, 1]");
  require(unit(c.track_detector_conf), "TRACK_DETECTOR_CONF must be within [0, 1]");
  require(unit(c.conf_plate), "CONF_PLATE must be within [0, 1]");
  require(unit(c.ocr_min_conf), "OCR_MIN_CONF must be within [0, 1]");
  require(unit(c.nms_threshold), "NMS_THRESHOLD must be within [0, 1]");
  require(unit(c.stitch_min_iou), "STITCH_MIN_IOU must be within [0, 1]");
  require(c.preprocess_target_size > 0, "PREPROCESS_TARGET_SIZE must be > 0");
  require(c.cpu_threads > 0, "CPU_THREADS must be > 0");
  for (const auto& [name, size] :
       {std::pair<const char*, int>{"PREPROCESS_TARGET_SIZE", c.preprocess_target_size},
        {"STAGE1_TARGET_SIZE", c.vehicle_target_size()},
        {"STAGE2_TARGET_SIZE", c.plate_target_size()}}) {
    require(size > 0 && size % 32 == 0, std::string(name) + " must be a positive multiple of 32");
  }
  require(c.ocr_every_n_frames >= 1, "OCR_EVERY_N_FRAMES must be >= 1");
  require(c.detect_every_n_frames >= 1, "DETECT_EVERY_N_FRAMES must be >= 1");
  require(c.plate_min_agreeing_reads >= 1, "PLATE_MIN_AGREEING_READS must be >= 1");
  require(c.plate_consensus_min_reads == 0 || c.plate_consensus_min_reads >= 2,
          "PLATE_CONSENSUS_MIN_READS must be 0 (off) or >= 2");
  require(c.plate_consensus_margin >= 0.0, "PLATE_CONSENSUS_MARGIN must be >= 0");
  require(c.plate_two_line_max_aspect >= 0.0, "PLATE_TWO_LINE_MAX_ASPECT must be >= 0");
  require(c.plate_crop_padding >= 0.0 && c.plate_crop_padding_y >= 0.0,
          "PLATE_CROP_PADDING and PLATE_CROP_PADDING_Y must be >= 0");
  require(c.plate_attempts_budget >= 0, "PLATE_ATTEMPTS_BUDGET must be >= 0");
  require(c.plate_attempts_slow_every_n >= 1, "PLATE_ATTEMPTS_SLOW_EVERY_N must be >= 1");
  require(c.plate_attempts_reset_growth > 1.0, "PLATE_ATTEMPTS_RESET_GROWTH must be > 1");
  require(c.plate_relock_ratio >= 0.0, "PLATE_RELOCK_RATIO must be >= 0");
  require(c.target_fps >= 0.0 && c.max_frame_lag_sec >= 0.0,
          "TARGET_FPS and MAX_FRAME_LAG_SEC must be >= 0");
  require(c.plate_max_trim >= 0, "PLATE_MAX_TRIM must be >= 0");
  try {
    const std::regex check(c.plate_regex);
    static_cast<void>(check);
  } catch (const std::regex_error& e) {
    throw ConfigError(std::string("PLATE_REGEX is not a valid regular expression: ") + e.what());
  }
  // Which names exist depends on the build (BackendRegistry): an unknown one fails at model load.
  require(!c.inference_backend.empty(), "INFERENCE_BACKEND must not be empty (use auto)");
  require(c.category_buffer_size >= 1, "CATEGORY_BUFFER_SIZE must be >= 1");
  require(c.track_grace_sec >= 0.0, "TRACK_GRACE_SEC must be >= 0");
  require(c.track_pause_credit_sec >= 0.0, "TRACK_PAUSE_CREDIT_SEC must be >= 0");
  require(unit(c.event_min_travel), "EVENT_MIN_TRAVEL must be within [0, 1]");
  require(c.parked_after_sec >= 0.0, "PARKED_AFTER_SEC must be >= 0");
  require(c.parked_max_move >= 0.0 && c.parked_max_move < c.parked_resume_move &&
              c.parked_resume_move <= 1.0,
          "PARKED_MAX_MOVE and PARKED_RESUME_MOVE must satisfy 0 <= max < resume <= 1");
  require(c.parked_max_move_box >= 0.0 && c.parked_max_move_box < c.parked_resume_move_box &&
              c.parked_resume_move_box <= 1.0,
          "PARKED_MAX_MOVE_BOX and PARKED_RESUME_MOVE_BOX must satisfy 0 <= max < resume <= 1");
  require(c.parked_ocr_interval_sec >= 0.0, "PARKED_OCR_INTERVAL_SEC must be >= 0");
  require(c.parked_ocr_max_attempts >= 0, "PARKED_OCR_MAX_ATTEMPTS must be >= 0");
  require(c.parked_heartbeat_seconds >= 0.0, "PARKED_HEARTBEAT_SECONDS must be >= 0");
  require(c.plate_min_aspect > 0.0 && c.plate_min_aspect <= c.plate_max_aspect,
          "PLATE_MIN_ASPECT must be > 0 and <= PLATE_MAX_ASPECT");
}

}  // namespace

AppConfig AppConfig::from_env(const EnvLookup& lookup) {
  AppConfig c;
  const EnvReader r(lookup);

  const auto url = lookup("RABBITMQ_URL");
  if (!url || is_blank(*url)) {
    throw ConfigError("RABBITMQ_URL is required");
  }
  c.rabbitmq_url = *url;

  r.read("rabbitmq_exchange", c.rabbitmq_exchange);
  r.read("rabbitmq_frames_queue", c.rabbitmq_frames_queue);
  r.read("use_gpu", c.use_gpu);
  r.read("conf_vehicle", c.conf_vehicle);
  r.read("conf_plate", c.conf_plate);
  r.read("ocr_min_conf", c.ocr_min_conf);
  r.read("min_ocr_text_len", c.min_ocr_text_len);
  r.read("gpu_memory_mb", c.gpu_memory_mb);
  r.read("cpu_threads", c.cpu_threads);
  r.read("inference_backend", c.inference_backend);
  r.read("preprocess_target_size", c.preprocess_target_size);
  r.read("stage1_model_dir", c.stage1_model_dir);
  r.read("stage2_model_dir", c.stage2_model_dir);
  r.read("nms_threshold", c.nms_threshold);
  r.read("min_box_w", c.min_box_w);
  r.read("min_box_h", c.min_box_h);
  r.read("vehicle_crop_padding", c.vehicle_crop_padding);
  r.read("plate_crop_padding", c.plate_crop_padding);
  c.plate_crop_padding_y = c.plate_crop_padding;  // one value pads both ways unless ..._Y is set
  r.read("plate_crop_padding_y", c.plate_crop_padding_y);
  r.read("tall_vehicle_area_threshold", c.tall_vehicle_area_threshold);
  r.read("tall_vehicle_slice_ratio", c.tall_vehicle_slice_ratio);
  r.read("plate_min_aspect", c.plate_min_aspect);
  r.read("plate_max_aspect", c.plate_max_aspect);
  r.read("plate_max_area_ratio", c.plate_max_area_ratio);
  r.read("plate_suspicious_area_ratio", c.plate_suspicious_area_ratio);
  r.read("min_plate_pct_w", c.min_plate_pct_w);
  r.read("min_plate_pct_h", c.min_plate_pct_h);
  r.read("plate_lock_score", c.plate_lock_score);
  r.read("category_buffer_size", c.category_buffer_size);
  r.read("track_grace_sec", c.track_grace_sec);
  r.read("track_pause_credit_sec", c.track_pause_credit_sec);
  r.read("stitch_min_iou", c.stitch_min_iou);
  r.read("stitch_max_center_dist", c.stitch_max_center_dist);
  r.read("bytetrack_lost_buffer", c.bytetrack_lost_buffer);
  r.read("bytetrack_min_matching_threshold", c.bytetrack_min_matching_threshold);
  r.read("bytetrack_frame_rate", c.bytetrack_frame_rate);
  r.read("track_detector_conf", c.track_detector_conf);
  r.read("new_track_maturity_sec", c.new_track_maturity_sec);
  r.read("publish_mature_only", c.publish_mature_only);
  r.read("event_heartbeat_seconds", c.event_heartbeat_seconds);
  r.read("event_min_travel", c.event_min_travel);
  r.read("parked_after_sec", c.parked_after_sec);
  r.read("parked_max_move", c.parked_max_move);
  r.read("parked_resume_move", c.parked_resume_move);
  r.read("parked_max_move_box", c.parked_max_move_box);
  r.read("parked_resume_move_box", c.parked_resume_move_box);
  r.read("parked_ocr_interval_sec", c.parked_ocr_interval_sec);
  r.read("parked_ocr_max_attempts", c.parked_ocr_max_attempts);
  r.read("parked_heartbeat_seconds", c.parked_heartbeat_seconds);
  r.read("stage1_target_size", c.stage1_target_size);
  r.read("stage2_target_size", c.stage2_target_size);
  r.read("ocr_every_n_frames", c.ocr_every_n_frames);
  r.read("ocr_after_lock_every_n", c.ocr_after_lock_every_n);
  r.read("ocr_max_reads_per_track", c.ocr_max_reads_per_track);
  r.read("ocr_min_crop_w", c.ocr_min_crop_w);
  r.read("ocr_min_crop_h", c.ocr_min_crop_h);
  r.read("ocr_min_sharpness", c.ocr_min_sharpness);
  r.read("ocr_gate_crop_padding", c.ocr_gate_crop_padding);
  r.read("ocr_cpu_threads", c.ocr_cpu_threads);
  r.read("plate_regex", c.plate_regex);
  r.read("plate_positional_fix", c.plate_positional_fix);
  r.read("plate_allow_bh", c.plate_allow_bh);
  r.read("plate_one_digit_district", c.plate_one_digit_district);
  r.read("plate_one_digit_district_states", c.plate_one_digit_district_states);
  r.read("plate_two_line_max_aspect", c.plate_two_line_max_aspect);
  r.read("plate_validate_state_code", c.plate_validate_state_code);
  r.read("plate_max_trim", c.plate_max_trim);
  r.read("plate_edit_penalty", c.plate_edit_penalty);
  r.read("plate_min_agreeing_reads", c.plate_min_agreeing_reads);
  r.read("plate_consensus_min_reads", c.plate_consensus_min_reads);
  r.read("plate_consensus_margin", c.plate_consensus_margin);
  r.read("plate_attempts_budget", c.plate_attempts_budget);
  r.read("plate_attempts_slow_every_n", c.plate_attempts_slow_every_n);
  r.read("plate_attempts_reset_growth", c.plate_attempts_reset_growth);
  r.read("plate_relock_ratio", c.plate_relock_ratio);
  r.read("stitch_min_score", c.stitch_min_score);
  r.read("stitch_exclude_live", c.stitch_exclude_live);
  r.read("stitch_split_on_plate_conflict", c.stitch_split_on_plate_conflict);
  r.read("stitch_conflict_min_edits", c.stitch_conflict_min_edits);
  r.read("detect_every_n_frames", c.detect_every_n_frames);
  r.read("target_fps", c.target_fps);
  r.read("max_frame_lag_sec", c.max_frame_lag_sec);
  r.read("stats_log_interval_sec", c.stats_log_interval_sec);

  validate(c);
  return c;
}

EnvLookup AppConfig::process_env() {
  return [](std::string_view name) -> std::optional<std::string> {
    const std::string key(name);
    // NOLINTNEXTLINE(concurrency-mt-unsafe): read once at start-up, before threads exist.
    const char* value = std::getenv(key.c_str());
    if (value == nullptr) {
      return std::nullopt;
    }
    return std::string(value);
  };
}

std::string AppConfig::describe() const {
  std::ostringstream o;
  o << "RABBITMQ_URL=<redacted>\n"
    << "RABBITMQ_EXCHANGE=" << rabbitmq_exchange << "\n"
    << "RABBITMQ_FRAMES_QUEUE=" << rabbitmq_frames_queue << "\n"
    << "INFERENCE_BACKEND=" << inference_backend << "\n"
    << "USE_GPU=" << (use_gpu ? "true" : "false") << "\n"
    << "CONF_VEHICLE=" << conf_vehicle << "\n"
    << "TRACK_DETECTOR_CONF=" << track_detector_conf << "\n"
    << "CONF_PLATE=" << conf_plate << "\n"
    << "OCR_MIN_CONF=" << ocr_min_conf << "\n"
    << "PLATE_LOCK_SCORE=" << plate_lock_score << "\n"
    << "PLATE_CROP_PADDING=" << plate_crop_padding << "\n"
    << "PLATE_CROP_PADDING_Y=" << plate_crop_padding_y << "\n"
    << "OCR_GATE_CROP_PADDING=" << ocr_gate_crop_padding << "\n"
    << "TRACK_GRACE_SEC=" << track_grace_sec << "\n"
    << "NEW_TRACK_MATURITY_SEC=" << new_track_maturity_sec << "\n"
    << "PUBLISH_MATURE_ONLY=" << (publish_mature_only ? "true" : "false") << "\n"
    << "EVENT_HEARTBEAT_SECONDS=" << event_heartbeat_seconds << "\n"
    << "PARKED_AFTER_SEC=" << parked_after_sec << "\n"
    << "PARKED_OCR_MAX_ATTEMPTS=" << parked_ocr_max_attempts << "\n"
    << "PARKED_HEARTBEAT_SECONDS=" << parked_heartbeat_seconds << "\n";
  return o.str();
}

}  // namespace sentinel::core
