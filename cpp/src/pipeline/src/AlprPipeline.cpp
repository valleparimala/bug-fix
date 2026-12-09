#include "AlprPipeline.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "EventGate.h"
#include "Geometry.h"
#include "Log.h"
#include "OcrBudget.h"
#include "PlateStatus.h"
#include "VehicleClasses.h"
#include "VehicleLog.h"

namespace sentinel::pipeline {

constexpr core::Logger kLog{"AlprPipeline"};

namespace {

std::shared_ptr<PipelineStats> stats_or_new(
    std::shared_ptr<PipelineStats> stats,
    const core::AppConfig& config) {
  return stats
             ? std::move(stats)
             : std::make_shared<PipelineStats>(
                   config.stats_log_interval_sec);
}

// Flushes the periodic [STATS] line on every exit path,
// like the finally of the Python callback.
class StatsFlush {
 public:
  StatsFlush(
      PipelineStats& stats,
      const alpr::VehicleRegistry& registry)
      : stats_(stats), registry_(registry) {}

  StatsFlush(const StatsFlush&) = delete;
  StatsFlush& operator=(const StatsFlush&) = delete;
  StatsFlush(StatsFlush&&) = delete;
  StatsFlush& operator=(StatsFlush&&) = delete;

  ~StatsFlush() {
    const double wall =
        std::chrono::duration<double>(
            std::chrono::steady_clock::now()
                .time_since_epoch())
            .count();

    if (const auto line =
            stats_.maybe_flush(wall, registry_.size())) {
      kLog.info(*line);
    }
  }

 private:
  PipelineStats& stats_;
  const alpr::VehicleRegistry& registry_;
};

void log_identity(
    const alpr::ObserveResult& observed,
    const std::string& camera_id,
    int track_id,
    const std::string& category) {
  if (observed.stitched) {
    kLog.debug(
        "track stitched onto an existing vehicle",
        {
            {"camera", camera_id},
            {"vehicle", observed.state.stable_id},
            {"track", std::to_string(track_id)}
        });
  } else if (
      observed.is_new &&
      core::log_enabled(core::LogLevel::kDebug)) {
    kLog.debug(
        "new vehicle",
        {
            {"camera", camera_id},
            {"vehicle", observed.state.stable_id},
            {"track", std::to_string(track_id)},
            {"class", category}
        });
  }
}

// One summary line per vehicle when it is forgotten.
void log_departure(
    const alpr::VehicleState& state,
    const core::AppConfig& config) noexcept {
  if (!core::log_enabled(core::LogLevel::kInfo)) {
    return;
  }

  try {
    core::LogFields fields =
        vehicle_log_fields(state, config);

    fields.emplace_back(
        "seconds",
        two_decimals(state.last_seen - state.first_seen));

    fields.emplace_back(
        "frames",
        std::to_string(state.frames_seen));

    fields.emplace_back(
        "published",
        state.published_initial || state.has_plate
            ? "yes"
            : "no");

    kLog.info("vehicle left", fields);

  } catch (const std::exception&) {
    // Logging failures must not interrupt the pipeline.
  }
}

// A locked plate that is not being re-checked after
// a stitch needs no more reads.
bool plate_settled(const alpr::VehicleState& state) {
  return state.plates.locked().has_value() &&
         !state.plates.needs_reverify();
}

// Score floor of the vehicle detector.
double detector_floor(const core::AppConfig& config) {
  return config.track_detector_conf > 0.0
             ? std::min(
                   config.track_detector_conf,
                   config.conf_vehicle)
             : config.conf_vehicle;
}

// Silence from a camera longer than this is a pause.
constexpr double kPauseGapSec = 2.0;

}  // namespace

AlprPipeline::AlprPipeline(
    core::AppConfig config,
    std::unique_ptr<infer::IObjectDetector> vehicle_detector,
    std::unique_ptr<infer::IObjectDetector> plate_detector,
    std::unique_ptr<infer::ITextRecognizer> recognizer,
    alpr::VehicleRegistry::IdSuffixGenerator ids,
    Clock clock,
    std::shared_ptr<PipelineStats> stats)
    : config_(std::move(config)),
      vehicle_detector_(std::move(vehicle_detector)),
      clock_(std::move(clock)),
      stats_(stats_or_new(std::move(stats), config_)),
      tracker_(config_, stats_),
      registry_(config_, std::move(ids)),
      reader_(
          config_,
          std::move(plate_detector),
          std::move(recognizer),
          stats_),
      parked_(config_) {
  if (!vehicle_detector_ || !clock_) {
    throw infer::InferenceError(
        "AlprPipeline needs a vehicle detector and a clock");
  }
}

FrameResult AlprPipeline::process(
    const std::string& camera_id,
    const cv::Mat& frame,
    const cv::Mat& detail) {
  stats_->count("frames_in");
  stats_->count("frames_proc");

  const StatsFlush flush(*stats_, registry_);
  const auto frame_timer = stats_->timer("frame");

  return process_frame(camera_id, frame, detail);
}

FrameResult AlprPipeline::process_frame(
    const std::string& camera_id,
    const cv::Mat& frame,
    const cv::Mat& detail) {
  FrameResult result;

  if (frame.empty()) {
    return result;
  }

  // Stage 1: Vehicle detection.
  std::vector<infer::RawBox> raw;

  {
    const auto timer = stats_->timer("det");

    raw = vehicle_detector_->predict(
        frame,
        detector_floor(config_));
  }

  const double now = clock_();

  note_frame_time(camera_id, now);

  registry_.expire(
      now,
      [this](const alpr::VehicleState& gone) {
        log_departure(gone, config_);
      });

  tracker_.forget_inactive(
      [this](const std::string& camera) {
        return registry_.has_camera(camera);
      });

  if (raw.empty()) {
    return result;
  }

  const std::vector<TrackedVehicle> tracked =
      tracker_.track(camera_id, raw);

  std::vector<int> live_track_ids;
  live_track_ids.reserve(tracked.size());

  for (const TrackedVehicle& t : tracked) {
    live_track_ids.push_back(t.tracker_id);
  }

  for (const TrackedVehicle& t : tracked) {
    const vision::Detection& d = t.detection;

    const alpr::IntBox box{
        static_cast<int>(d.box.x1),
        static_cast<int>(d.box.y1),
        static_cast<int>(d.box.x2),
        static_cast<int>(d.box.y2)
    };

    const vision::PctBox pct =
        vision::to_percentage(
            frame.rows,
            frame.cols,
            box.x1,
            box.y1,
            box.x2,
            box.y2);

    const alpr::VehicleState& state =
        update_vehicle(
            frame,
            detail,
            camera_id,
            t,
            live_track_ids,
            now,
            box,
            pct);

    events::VehicleDetection out;

    out.class_name = state.final_category;
    out.confidence = d.conf;
    out.bbox = pct;
    out.track_id = t.tracker_id;
    out.stable_vehicle_id = state.stable_id;
    out.license_plate = state.plates.locked();

    // Transfer unconfirmed OCR results for operator review.
    // Keep these separate from confirmed registration numbers.
    if (!out.license_plate.has_value()) {
      out.ocr_candidate = state.ocr_candidate;
      out.ocr_candidate_confidence =
          state.ocr_candidate_confidence;
    }

    out.plate_status =
        std::string(vehicle_plate_status(state, config_));

    result.detections.push_back(std::move(out));

    if (std::find(
            result.situations.begin(),
            result.situations.end(),
            state.final_category) ==
        result.situations.end()) {
      result.situations.push_back(state.final_category);
    }
  }

  decide_publish(result, now);

  if (core::log_enabled(core::LogLevel::kDebug)) {
    kLog.debug(
        "frame processed",
        {
            {"camera", camera_id},
            {"raw_detections", std::to_string(raw.size())},
            {"tracked", std::to_string(tracked.size())},
            {"active_vehicles", std::to_string(registry_.size())},
            {"publish", result.publish ? "true" : "false"}
        });
  }

  return result;
}

// Resolves the tracked vehicle's identity and reads its
// plate when the OCR budget allows.
alpr::VehicleState& AlprPipeline::update_vehicle(
    const cv::Mat& frame,
    const cv::Mat& detail,
    const std::string& camera_id,
    const TrackedVehicle& tracked,
    const std::vector<int>& live_track_ids,
    double now,
    const alpr::IntBox& box,
    const vision::PctBox& pct) {
  const alpr::Observation obs{
      camera_id,
      tracked.tracker_id,
      box,
      vehicle_class_name(tracked.detection.class_id),
      now,
      frame.cols,
      frame.rows,
      &live_track_ids
  };

  const alpr::ObserveResult observed =
      registry_.observe(obs);

  log_identity(
      observed,
      camera_id,
      tracked.tracker_id,
      obs.category);

  alpr::VehicleState* state = &observed.state;

  ++state->frames_seen;

  log_parking(
      parked_.update(
          state->parking,
          box,
          frame.cols,
          frame.rows,
          now),
      *state,
      now);

  if (pct.w < config_.min_plate_pct_w ||
      pct.h < config_.min_plate_pct_h) {
    return *state;
  }

  if (const auto skip =
          alpr::ocr_skip_reason(*state, config_)) {
    stats_->count(std::string("skip_") + *skip);
    return *state;
  }

  if (!parked_.plate_attempt_due(
          state->parking,
          plate_settled(*state),
          now)) {
    stats_->count("skip_parked");
    return *state;
  }

  const bool parked_attempt = state->parking.parked;

  if (parked_attempt) {
    ++state->parking.plate_attempts;
    state->parking.last_plate_attempt = now;

  } else {
    // Moving vehicle: follow the existing OCR budget.
    const double box_area =
        static_cast<double>(box.x2 - box.x1) *
        static_cast<double>(box.y2 - box.y1);

    if (!alpr::plate_attempt_due(
            *state,
            config_,
            box_area)) {
      stats_->count("skip_budget");
      return *state;
    }

    alpr::record_plate_attempt(*state);
  }

  // Existing plate detection and OCR recognition.
  reader_.read(frame, box, *state, detail);

  if (parked_attempt &&
      parked_.gave_up(
          state->parking,
          plate_settled(*state))) {
    kLog.info(
        "plate reading stopped while parked",
        vehicle_log_fields(*state, config_));
  }

  if (state->plates.split_pending()) {
    state = &registry_.split_stitched(*state, now);
  }

  return *state;
}

// Log a vehicle becoming parked or moving again.
void AlprPipeline::log_parking(
    alpr::ParkedDetector::Change change,
    const alpr::VehicleState& state,
    double now) const {
  if (change == alpr::ParkedDetector::Change::kNone ||
      !core::log_enabled(core::LogLevel::kInfo)) {
    return;
  }

  core::LogFields fields =
      vehicle_log_fields(state, config_);

  if (change ==
      alpr::ParkedDetector::Change::kParked) {
    kLog.info("vehicle parked", fields);
    return;
  }

  fields.emplace_back(
      "parked_seconds",
      two_decimals(now - state.parking.parked_since));

  kLog.info("vehicle moving again", fields);
}

// Preserve vehicle state during camera pauses.
void AlprPipeline::note_frame_time(
    const std::string& camera_id,
    double now) {
  const auto [it, first] =
      last_frame_at_.try_emplace(camera_id, now);

  if (first) {
    return;
  }

  const double gap = now - it->second;

  it->second = now;

  if (config_.track_pause_credit_sec > 0.0 &&
      gap > kPauseGapSec) {
    registry_.credit_idle(
        camera_id,
        std::min(
            gap,
            config_.track_pause_credit_sec));
  }
}

// Existing debounced event publishing and maturity checks.
void AlprPipeline::decide_publish(
    FrameResult& result,
    double now) {
  std::vector<bool> eligible(
      result.detections.size(),
      true);

  for (std::size_t i = 0;
       i < result.detections.size();
       ++i) {
    events::VehicleDetection& d =
        result.detections[i];

    alpr::VehicleState* state =
        registry_.find(d.stable_vehicle_id);

    if (state == nullptr) {
      eligible[i] = false;
      continue;
    }

    d.first_seen = state->first_seen;

       const bool has_plate =
        d.license_plate.has_value();

    const bool has_ocr_candidate =
        !state->ocr_candidate.empty() &&
        state->ocr_candidate_confidence >= config_.ocr_min_conf;

    const bool allow_candidate_update =
        state->published_initial && has_ocr_candidate;

    if (!has_plate &&
        !allow_candidate_update &&
        state->travel < config_.event_min_travel) {
      d.mature = false;
      eligible[i] = false;
      continue;
    }

    if (events::should_publish(
            *state,
            has_plate,
            now,
            config_)) {
      result.publish = true;
    }

    d.mature =
        state->published_initial || state->has_plate;

   eligible[i] =
    (now - state->first_seen) >=
        config_.new_track_maturity_sec ||
    has_plate ||
    allow_candidate_update;
  }

  if (!result.publish ||
      !config_.publish_mature_only) {
    return;
  }

  std::vector<events::VehicleDetection> kept;
  std::vector<std::string> situations;

  for (std::size_t i = 0;
       i < result.detections.size();
       ++i) {
    if (!eligible[i]) {
      continue;
    }

    const std::string& category =
        result.detections[i].class_name;

    if (std::find(
            situations.begin(),
            situations.end(),
            category) == situations.end()) {
      situations.push_back(category);
    }

    kept.push_back(
        std::move(result.detections[i]));
  }

  result.detections = std::move(kept);
  result.situations = std::move(situations);
}

}  // namespace sentinel::pipeline