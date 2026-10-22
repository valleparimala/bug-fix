#include "pipeline/AlprPipeline.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "alpr/PlateSelector.hpp"
#include "alpr/PlateText.hpp"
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
      registry_(config_, std::move(ids)) {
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

  // Stage 3: text recognition. A failed OCR call must not take the stream down.
  try {
    const infer::OcrResult read = ocr_->recognize(plate_crop);
    const std::string clean = alpr::sanitize_plate_text(alpr::clean_plate_text(read.text));
    if (static_cast<int>(clean.size()) >= config_.min_ocr_text_len &&
        read.conf >= config_.ocr_min_conf) {
      state.plates.submit(clean, read.conf, config_);
      return;
    }
  } catch (const infer::InferenceError&) {
    ++ocr_failures_;
  }
  state.plates.submit("", 0.0, config_);
}

FrameResult AlprPipeline::process(const std::string& camera_id, const cv::Mat& frame) {
  FrameResult result;
  if (frame.empty()) return result;

  // Stage 1: vehicles. The clock is read afterwards, as the Python worker does.
  const std::vector<infer::RawBox> raw = vehicle_detector_->predict(frame, config_.conf_vehicle);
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

  for (const vision::TrackedDetection& t : tracker->second.update(detections)) {
    const vision::Detection& d = detections[t.detection_index];
    const alpr::IntBox box{static_cast<int>(d.box.x1), static_cast<int>(d.box.y1),
                           static_cast<int>(d.box.x2), static_cast<int>(d.box.y2)};
    const char* raw_category = vehicle_class_name(d.class_id);

    const alpr::Observation obs{camera_id, t.tracker_id, box,       raw_category,
                                now,       frame.cols,   frame.rows};
    alpr::VehicleState& state = registry_.observe(obs).state;

    const vision::PctBox pct =
        vision::to_percentage(frame.rows, frame.cols, box.x1, box.y1, box.x2, box.y2);
    if (pct.w >= config_.min_plate_pct_w && pct.h >= config_.min_plate_pct_h)
      run_alpr(frame, box, state);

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
  return result;
}

}  // namespace sentinel::pipeline
