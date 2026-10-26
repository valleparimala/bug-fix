#include "pipeline/PlateReader.hpp"

#include <algorithm>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <utility>
#include <vector>

#include "alpr/PlateSelector.hpp"
#include "pipeline/VehicleClasses.hpp"

namespace sentinel::pipeline {
namespace {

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

}  // namespace

PlateReader::PlateReader(const core::AppConfig& config,
                         std::unique_ptr<infer::IObjectDetector> plate_detector,
                         std::unique_ptr<infer::ITextRecognizer> recognizer,
                         std::shared_ptr<PipelineStats> stats)
    : config_(config),
      plate_detector_(std::move(plate_detector)),
      recognizer_(std::move(recognizer)),
      stats_(std::move(stats)),
      rules_(config) {
  if (!plate_detector_ || !recognizer_ || !stats_) {
    throw infer::InferenceError("PlateReader needs a plate detector, a recognizer and stats");
  }
}

std::optional<cv::Mat> PlateReader::locate_plate(const cv::Mat& frame, const alpr::IntBox& vehicle,
                                                 const alpr::VehicleState& state) {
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
  if (vx2 <= vx1 || vy2 <= vy1) {
    return std::nullopt;
  }
  const cv::Mat vehicle_crop = frame(cv::Rect(vx1, vy1, vx2 - vx1, vy2 - vy1));

  // Stage 2: plate localisation.
  std::vector<alpr::PlateBox> plates;
  {
    const auto timer = stats_->timer("plate");
    for (const infer::RawBox& b : plate_detector_->predict(vehicle_crop, config_.conf_plate)) {
      plates.push_back({b.x1, b.y1, b.x2, b.y2, b.conf, b.cls_id});
    }
  }
  if (plates.empty()) {
    return std::nullopt;
  }
  const auto selected =
      alpr::choose_plate_candidate(vehicle_crop.cols, vehicle_crop.rows, plates, config_);
  if (!selected) {
    return std::nullopt;
  }

  const int plate_pad_w =
      static_cast<int>((selected->x2 - selected->x1) * config_.plate_crop_padding);
  const int plate_pad_h =
      static_cast<int>((selected->y2 - selected->y1) * config_.plate_crop_padding);
  const int cx1 = std::max(0, selected->x1 - plate_pad_w);
  const int cy1 = std::max(0, selected->y1 - plate_pad_h);
  const int cx2 = std::min(vehicle_crop.cols, selected->x2 + plate_pad_w);
  const int cy2 = std::min(vehicle_crop.rows, selected->y2 + plate_pad_h);
  if (cx2 <= cx1 || cy2 <= cy1) {
    return std::nullopt;
  }
  return vehicle_crop(cv::Rect(cx1, cy1, cx2 - cx1, cy2 - cy1));
}

// OCR budget gates. A rejected crop does not use up the vehicle's OCR stride slot.
bool PlateReader::passes_ocr_gates(const cv::Mat& plate_crop, double& sharpness) {
  sharpness = -1.0;
  if (plate_crop.cols < config_.ocr_min_crop_w || plate_crop.rows < config_.ocr_min_crop_h) {
    stats_->count("skip_small");
    return false;
  }
  if (config_.ocr_min_sharpness > 0.0) {
    sharpness = laplacian_variance(plate_crop);
    if (sharpness < config_.ocr_min_sharpness) {
      stats_->count("skip_blur");
      return false;
    }
  }
  return true;
}

void PlateReader::submit(alpr::VehicleState& state, const core::LogFields& who,
                         const std::optional<std::string>& plate, double weight) const {
  const bool was_locked = state.plates.locked().has_value();
  const bool was_reverifying = state.plates.needs_reverify();
  const std::string before = state.plates.locked().value_or("");
  const auto outcome = state.plates.submit(plate, weight, config_);
  core::LogFields fields = who;
  if (outcome.locked) {
    fields.emplace_back("plate", *outcome.locked);
  }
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
}

void PlateReader::recognise_and_vote(const cv::Mat& plate_crop, double sharpness,
                                     alpr::VehicleState& state) {
  const core::LogFields who = {{"camera", state.camera_id},
                               {"vehicle", state.stable_id},
                               {"track", std::to_string(state.track_id)}};
  try {
    infer::OcrResult text_read;
    {
      const auto timer = stats_->timer("ocr");
      text_read = recognizer_->recognize(plate_crop);
    }
    const std::string clean = alpr::clean_plate_text(text_read.text);
    if (static_cast<int>(clean.size()) >= config_.min_ocr_text_len &&
        text_read.conf >= config_.ocr_min_conf) {
      const std::optional<alpr::PlateRead> resolved = rules_.resolve(clean);
      if (!resolved) {
        if (core::log_enabled(core::LogLevel::kDebug)) {
          core::LogFields f = who;
          f.emplace_back("text", clean);
          f.emplace_back("conf", std::to_string(text_read.conf));
          core::log_debug("OCR read rejected (not a plate)", f);
        }
        submit(state, who, std::nullopt, 0.0);
        return;
      }
      if (core::log_enabled(core::LogLevel::kDebug)) {
        core::LogFields f = who;
        f.emplace_back("text", clean);
        f.emplace_back("plate", resolved->plate);
        f.emplace_back("conf", std::to_string(text_read.conf));
        f.emplace_back("edits", std::to_string(resolved->edits));
        f.emplace_back("sharpness", std::to_string(sharpness));
        core::log_debug("OCR read", f);
      }
      submit(state, who, resolved->plate,
             text_read.conf * std::pow(config_.plate_edit_penalty, resolved->edits));
      return;
    }
  } catch (const infer::InferenceError& e) {
    ++ocr_failures_;
    core::LogFields f = who;
    f.emplace_back("failures", std::to_string(ocr_failures_));
    core::log_warn(std::string("OCR failed: ") + e.what(), f);
  }
  submit(state, who, std::nullopt, 0.0);
}

void PlateReader::read(const cv::Mat& frame, const alpr::IntBox& vehicle,
                       alpr::VehicleState& state) {
  const std::optional<cv::Mat> plate_crop = locate_plate(frame, vehicle, state);
  if (!plate_crop) {
    return;
  }
  double sharpness = -1.0;
  if (!passes_ocr_gates(*plate_crop, sharpness)) {
    return;
  }
  state.last_ocr_frame = state.frames_seen;
  ++state.ocr_reads;
  recognise_and_vote(*plate_crop, sharpness, state);
}

}  // namespace sentinel::pipeline
