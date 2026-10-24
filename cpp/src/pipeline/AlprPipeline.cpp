#include "pipeline/AlprPipeline.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <utility>

#include "alpr/OcrBudget.hpp"
#include "alpr/PlateSelector.hpp"
#include "alpr/PlateText.hpp"
#include "core/Log.hpp"
#include "events/EventGate.hpp"
#include "vision/Geometry.hpp"
#include "vision/Nms.hpp"

namespace sentinel::pipeline {
namespace {

// Class ids of the vehicle model that count as vehicles (id 0 = person, 16 = number plate).
constexpr int kFirstVehicleClass = 1;
constexpr std::array<const char*, 15> kVehicleClassNames = {
    "car",         "suv",       "van",          "bus",
    "motorcycle",  "truck",     "pickup_truck", "machinery_vehicle",
    "sports_car",  "scooter",   "tricycle",     "fire_truck",
    "heavy_truck", "ambulance", "rickshaw"};

const char* vehicle_class_name(int class_id) {
  const int idx = class_id - kFirstVehicleClass;
  if (idx < 0 || idx >= static_cast<int>(kVehicleClassNames.size())) return nullptr;
  return kVehicleClassNames[static_cast<std::size_t>(idx)];
}

// Tall vehicles carry a low, bumper-mounted plate: when they fill the frame the top is cropped.
bool is_tall_vehicle(const std::string& category) {
  return category == "bus" || category == "truck" || category == "heavy_truck" ||
         category == "fire_truck";
}

// Variance of the Laplacian of the grey crop: the sharpness score of the OCR gate.
double laplacian_variance(const cv::Mat& bgr) {
  cv::Mat grey;
  cv::cvtColor(bgr, grey, cv::COLOR_BGR2GRAY);
  cv::Mat lap;
  cv::Laplacian(grey, lap, CV_64F);
  cv::Scalar mean;
  cv::Scalar stddev;
  cv::meanStdDev(lap, mean, stddev);
  return stddev[0] * stddev[0];
}

vision::ByteTrackParams tracker_params(const core::AppConfig& c) {
  vision::ByteTrackParams p;
  p.track_activation_threshold = c.conf_vehicle;
  p.lost_track_buffer = c.bytetrack_lost_buffer;
  p.minimum_matching_threshold = c.bytetrack_min_matching_threshold;
  p.frame_rate = c.bytetrack_frame_rate;
  return p;
}

}  // namespace

AlprPipeline::AlprPipeline(core::AppConfig config,
                           std::unique_ptr<infer::DetectorEngine> vehicle_detector,
                           std::unique_ptr<infer::DetectorEngine> plate_detector,
                           std::unique_ptr<infer::OcrEngine> ocr,
                           alpr::VehicleRegistry::IdSuffixGenerator ids, Clock clock)
    : config_(std::move(config)),
      vehicle_detector_(std::move(vehicle_detector)),
      plate_detector_(std::move(plate_detector)),
      ocr_(std::move(ocr)),
      clock_(std::move(clock)),
      track_ids_(std::make_shared<vision::TrackIdSource>()),
      registry_(config_, std::move(ids)),
      rules_(config_),
      stats_(std::make_shared<PipelineStats>(config_.stats_log_interval_sec)) {
  if (!vehicle_detector_ || !plate_detector_ || !ocr_ || !clock_) {
    throw infer::InferenceError("AlprPipeline needs both detectors, an OCR engine and a clock");
  }
}

std::vector<std::string> AlprPipeline::tracker_cameras() const {
  std::vector<std::string> cams;
  cams.reserve(trackers_.size());
  for (const auto& entry : trackers_) cams.push_back(entry.first);  // std::map: sorted
  return cams;
}

void AlprPipeline::run_alpr(const cv::Mat& frame, const alpr::IntBox& vehicle,
                            alpr::VehicleState& state) {
  const int w = frame.cols;
  const int h = frame.rows;

  const int pad_w = static_cast<int>((vehicle.x2 - vehicle.x1) * config_.vehicle_crop_padding);
  const int pad_h = static_cast<int>((vehicle.y2 - vehicle.y1) * config_.vehicle_crop_padding);
  const int vx1 = std::max(0, vehicle.x1 - pad_w);
  int vy1 = std::max(0, vehicle.y1 - pad_h);
  const int vx2 = std::min(w, vehicle.x2 + pad_w);
  const int vy2 = std::min(h, vehicle.y2 + pad_h);

  const int vh = vy2 - vy1;
  const int vw = vx2 - vx1;
  const double area_ratio =
      (static_cast<double>(vw) * vh) / (static_cast<double>(w) * static_cast<double>(h));
  if (is_tall_vehicle(state.final_category) && area_ratio > config_.tall_vehicle_area_threshold) {
    vy1 += static_cast<int>(vh * config_.tall_vehicle_slice_ratio);
  }
  if (vx2 <= vx1 || vy2 <= vy1) return;
  const cv::Mat vehicle_crop = frame(cv::Rect(vx1, vy1, vx2 - vx1, vy2 - vy1));

  // Stage 2: plate localisation.
  std::vector<alpr::PlateBox> plates;
  for (const infer::RawBox& b : plate_detector_->predict(vehicle_crop, config_.conf_plate)) {
    plates.push_back({b.x1, b.y1, b.x2, b.y2, b.conf, b.cls_id});
  }
  if (plates.empty()) return;
  const auto selected =
      alpr::choose_plate_candidate(vehicle_crop.cols, vehicle_crop.rows, plates, config_);
  if (!selected) return;

  const int plate_pad_w =
      static_cast<int>((selected->x2 - selected->x1) * config_.plate_crop_padding);
  const int plate_pad_h =
      static_cast<int>((selected->y2 - selected->y1) * config_.plate_crop_padding);
  const int cx1 = std::max(0, selected->x1 - plate_pad_w);
  const int cy1 = std::max(0, selected->y1 - plate_pad_h);
  const int cx2 = std::min(vehicle_crop.cols, selected->x2 + plate_pad_w);
  const int cy2 = std::min(vehicle_crop.rows, selected->y2 + plate_pad_h);
  if (cx2 <= cx1 || cy2 <= cy1) return;
  const cv::Mat plate_crop = vehicle_crop(cv::Rect(cx1, cy1, cx2 - cx1, cy2 - cy1));

  // OCR budget gates. A rejected crop does not use up the vehicle's OCR stride slot.
  if (plate_crop.cols < config_.ocr_min_crop_w || plate_crop.rows < config_.ocr_min_crop_h) {
    stats_->count("skip_small");
    return;
  }
  double sharpness = -1.0;
  if (config_.ocr_min_sharpness > 0.0) {
    sharpness = laplacian_variance(plate_crop);
    if (sharpness < config_.ocr_min_sharpness) {
      stats_->count("skip_blur");
      return;
    }
  }
  state.last_ocr_frame = state.frames_seen;
  ++state.ocr_reads;

  // Stage 3: text recognition. A failed OCR call must not take the stream down.
  const core::LogFields who = {{"camera", state.camera_id},
                               {"vehicle", state.stable_id},
                               {"track", std::to_string(state.track_id)}};
  const auto submit = [&](const std::optional<std::string>& plate, double weight) {
    const bool was_locked = state.plates.locked().has_value();
    const bool was_reverifying = state.plates.needs_reverify();
    const std::string before = state.plates.locked().value_or("");
    const auto outcome = state.plates.submit(plate, weight, config_);
    core::LogFields fields = who;
    if (outcome.locked) fields.emplace_back("plate", *outcome.locked);
    fields.emplace_back("reads", std::to_string(state.ocr_reads));
    if (outcome.relocked) {
      state.has_plate = false;  // re-publish with the corrected plate
      fields.emplace_back("previous_plate", before);
      core::log_info("plate relocked", fields);
    } else if (!was_locked && outcome.locked) {
      core::log_info("plate locked", fields);
    } else if (was_reverifying && !state.plates.needs_reverify() && !state.plates.split_pending()) {
      core::log_info("plate re-confirmed after track stitch", fields);
    }
  };
  try {
    infer::OcrResult read;
    {
      const auto timer = stats_->timer("ocr");
      read = ocr_->recognize(plate_crop);
    }
    const std::string clean = alpr::clean_plate_text(read.text);
    if (static_cast<int>(clean.size()) >= config_.min_ocr_text_len &&
        read.conf >= config_.ocr_min_conf) {
      const std::optional<alpr::PlateRead> resolved = rules_.resolve(clean);
      if (!resolved) {
        if (core::log_enabled(core::LogLevel::kDebug)) {
          core::LogFields f = who;
          f.emplace_back("text", clean);
          f.emplace_back("conf", std::to_string(read.conf));
          core::log_debug("OCR read rejected (not a plate)", f);
        }
        submit(std::nullopt, 0.0);
        return;
      }
      if (core::log_enabled(core::LogLevel::kDebug)) {
        core::LogFields f = who;
        f.emplace_back("text", clean);
        f.emplace_back("plate", resolved->plate);
        f.emplace_back("conf", std::to_string(read.conf));
        f.emplace_back("edits", std::to_string(resolved->edits));
        f.emplace_back("sharpness", std::to_string(sharpness));
        core::log_debug("OCR read", f);
      }
      submit(resolved->plate, read.conf * std::pow(config_.plate_edit_penalty, resolved->edits));
      return;
    }
  } catch (const infer::InferenceError& e) {
    ++ocr_failures_;
    core::LogFields f = who;
    f.emplace_back("failures", std::to_string(ocr_failures_));
    core::log_warn(std::string("OCR failed: ") + e.what(), f);
  }
  submit(std::nullopt, 0.0);
}

FrameResult AlprPipeline::process(const std::string& camera_id, const cv::Mat& frame) {
  stats_->count("frames_proc");
  // The [STATS] line is flushed on every exit path, like the `finally` of the Python callback.
  struct Flush {
    AlprPipeline& owner;
    explicit Flush(AlprPipeline& o) : owner(o) {}
    Flush(const Flush&) = delete;
    Flush& operator=(const Flush&) = delete;
    Flush(Flush&&) = delete;
    Flush& operator=(Flush&&) = delete;
    ~Flush() {
      const double wall =
          std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
              .count();
      if (const auto line = owner.stats_->maybe_flush(wall, owner.registry_.size()))
        core::log_info(*line);
    }
  };
  const Flush flush{*this};
  const auto frame_timer = stats_->timer("frame");
  return process_frame(camera_id, frame);
}

FrameResult AlprPipeline::process_frame(const std::string& camera_id, const cv::Mat& frame) {
  FrameResult result;
  if (frame.empty()) return result;

  // Stage 1: vehicles. The clock is read afterwards, as the Python worker does.
  std::vector<infer::RawBox> raw;
  {
    const auto timer = stats_->timer("det");
    raw = vehicle_detector_->predict(frame, config_.conf_vehicle);
  }
  const double now = clock_();

  registry_.expire(now);
  for (auto it = trackers_.begin(); it != trackers_.end();) {
    it = registry_.has_camera(it->first) ? std::next(it) : trackers_.erase(it);
  }
  if (raw.empty()) return result;

  std::vector<vision::Detection> candidates;
  for (const infer::RawBox& b : raw) {
    if (vehicle_class_name(b.cls_id) == nullptr) continue;
    candidates.push_back({{static_cast<double>(b.x1), static_cast<double>(b.y1),
                           static_cast<double>(b.x2), static_cast<double>(b.y2)},
                          b.conf,
                          b.cls_id});
  }
  if (candidates.empty()) return result;

  const std::vector<std::size_t> kept =
      vision::nms_class_agnostic(candidates, config_.nms_threshold);
  const std::vector<std::size_t> valid =
      vision::filter_min_size(candidates, kept, static_cast<double>(config_.min_box_w),
                              static_cast<double>(config_.min_box_h));
  if (valid.empty()) return result;
  std::vector<vision::Detection> detections;
  detections.reserve(valid.size());
  for (const std::size_t i : valid) detections.push_back(candidates[i]);

  auto tracker = trackers_.find(camera_id);
  if (tracker == trackers_.end()) {
    tracker =
        trackers_.emplace(camera_id, vision::ByteTrack(tracker_params(config_), track_ids_)).first;
  }

  std::vector<vision::TrackedDetection> tracked;
  {
    const auto timer = stats_->timer("track");
    tracked = tracker->second.update(detections);
  }
  std::vector<int> live_track_ids;
  live_track_ids.reserve(tracked.size());
  for (const vision::TrackedDetection& t : tracked) live_track_ids.push_back(t.tracker_id);

  for (const vision::TrackedDetection& t : tracked) {
    const vision::Detection& d = detections[t.detection_index];
    const alpr::IntBox box{static_cast<int>(d.box.x1), static_cast<int>(d.box.y1),
                           static_cast<int>(d.box.x2), static_cast<int>(d.box.y2)};
    const char* raw_category = vehicle_class_name(d.class_id);

    const alpr::Observation obs{camera_id, t.tracker_id, box,        raw_category,
                                now,       frame.cols,   frame.rows, &live_track_ids};
    const alpr::ObserveResult observed = registry_.observe(obs);
    alpr::VehicleState* state_ptr = &observed.state;
    if (observed.stitched) {
      core::log_debug("track stitched onto an existing vehicle",
                      {{"camera", camera_id},
                       {"vehicle", observed.state.stable_id},
                       {"track", std::to_string(t.tracker_id)}});
    } else if (observed.is_new && core::log_enabled(core::LogLevel::kDebug)) {
      core::log_debug("new vehicle", {{"camera", camera_id},
                                      {"vehicle", observed.state.stable_id},
                                      {"track", std::to_string(t.tracker_id)},
                                      {"class", obs.category}});
    }
    ++state_ptr->frames_seen;

    const vision::PctBox pct =
        vision::to_percentage(frame.rows, frame.cols, box.x1, box.y1, box.x2, box.y2);
    if (pct.w >= config_.min_plate_pct_w && pct.h >= config_.min_plate_pct_h) {
      if (const auto skip = alpr::ocr_skip_reason(*state_ptr, config_)) {
        stats_->count(std::string("skip_") + *skip);
      } else {
        run_alpr(frame, box, *state_ptr);
        if (state_ptr->plates.split_pending())
          state_ptr = &registry_.split_stitched(*state_ptr, now);
      }
    }
    const alpr::VehicleState& state = *state_ptr;

    events::VehicleDetection out;
    out.class_name = state.final_category;
    out.confidence = d.conf;
    out.bbox = pct;
    out.track_id = t.tracker_id;
    out.stable_vehicle_id = state.stable_id;
    out.license_plate = state.plates.locked();
    result.detections.push_back(std::move(out));

    if (std::find(result.situations.begin(), result.situations.end(), state.final_category) ==
        result.situations.end()) {
      result.situations.push_back(state.final_category);
    }
  }

  // Debounced publish decision (updates each vehicle's publish state).
  for (events::VehicleDetection& d : result.detections) {
    alpr::VehicleState* state = registry_.find(d.stable_vehicle_id);
    if (state == nullptr) continue;
    d.first_seen = state->first_seen;
    if (events::should_publish(*state, d.license_plate.has_value(), now, config_))
      result.publish = true;
  }
  if (core::log_enabled(core::LogLevel::kDebug)) {
    core::log_debug("frame processed", {{"camera", camera_id},
                                        {"raw_detections", std::to_string(raw.size())},
                                        {"tracked", std::to_string(tracked.size())},
                                        {"active_vehicles", std::to_string(registry_.size())},
                                        {"publish", result.publish ? "true" : "false"}});
  }
  return result;
}

}  // namespace sentinel::pipeline
