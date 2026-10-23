#include "core/Config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

#include "core/EnvReader.hpp"

namespace sentinel::core {
namespace {

bool is_blank(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c) != 0; });
}

void require(bool ok, const std::string& message) {
  if (!ok) throw ConfigError(message);
}

void validate(const AppConfig& c) {
  const auto unit = [](double v) { return v >= 0.0 && v <= 1.0; };
  require(unit(c.conf_vehicle), "CONF_VEHICLE must be within [0, 1]");
  require(unit(c.conf_plate), "CONF_PLATE must be within [0, 1]");
  require(unit(c.ocr_min_conf), "OCR_MIN_CONF must be within [0, 1]");
  require(unit(c.nms_threshold), "NMS_THRESHOLD must be within [0, 1]");
  require(unit(c.stitch_min_iou), "STITCH_MIN_IOU must be within [0, 1]");
  require(c.preprocess_target_size > 0, "PREPROCESS_TARGET_SIZE must be > 0");
  require(c.cpu_threads > 0, "CPU_THREADS must be > 0");
  require(c.inference_backend == "auto" || c.inference_backend == "openvino" ||
              c.inference_backend == "rknn",
          "INFERENCE_BACKEND must be auto, openvino or rknn");
  require(c.category_buffer_size >= 1, "CATEGORY_BUFFER_SIZE must be >= 1");
  require(c.track_grace_sec >= 0.0, "TRACK_GRACE_SEC must be >= 0");
  require(c.plate_min_aspect > 0.0 && c.plate_min_aspect <= c.plate_max_aspect,
          "PLATE_MIN_ASPECT must be > 0 and <= PLATE_MAX_ASPECT");
}

}  // namespace

AppConfig AppConfig::from_env(const EnvLookup& lookup) {
  AppConfig c;
  const EnvReader r(lookup);

  const auto url = lookup("RABBITMQ_URL");
  if (!url || is_blank(*url)) throw ConfigError("RABBITMQ_URL is required");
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
  r.read("stitch_min_iou", c.stitch_min_iou);
  r.read("stitch_max_center_dist", c.stitch_max_center_dist);
  r.read("bytetrack_lost_buffer", c.bytetrack_lost_buffer);
  r.read("bytetrack_min_matching_threshold", c.bytetrack_min_matching_threshold);
  r.read("bytetrack_frame_rate", c.bytetrack_frame_rate);
  r.read("new_track_maturity_sec", c.new_track_maturity_sec);
  r.read("event_heartbeat_seconds", c.event_heartbeat_seconds);

  validate(c);
  return c;
}

EnvLookup AppConfig::process_env() {
  return [](std::string_view name) -> std::optional<std::string> {
    const std::string key(name);
    // NOLINTNEXTLINE(concurrency-mt-unsafe): read once at start-up, before threads exist.
    const char* value = std::getenv(key.c_str());
    if (value == nullptr) return std::nullopt;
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
    << "CONF_PLATE=" << conf_plate << "\n"
    << "OCR_MIN_CONF=" << ocr_min_conf << "\n"
    << "PLATE_LOCK_SCORE=" << plate_lock_score << "\n"
    << "TRACK_GRACE_SEC=" << track_grace_sec << "\n"
    << "NEW_TRACK_MATURITY_SEC=" << new_track_maturity_sec << "\n"
    << "EVENT_HEARTBEAT_SECONDS=" << event_heartbeat_seconds << "\n";
  return o.str();
}

}  // namespace sentinel::core
