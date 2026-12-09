#include "PlateReader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <opencv2/imgproc.hpp>
#include <utility>
#include <vector>

#include "PlateSelector.h"
#include "PlateStatus.h"
#include "VehicleClasses.h"
#include "VehicleLog.h"

namespace sentinel::pipeline {

constexpr core::Logger kLog{"PlateReader"};
namespace {

// The OCR resizes every plate to this height (infer/OcrEngine.cpp).
constexpr int kOcrHeight = 48;

// The region `r` of `frame`, taken from `detail` (the same picture, larger) when there is one.
cv::Mat crop_region(const cv::Mat& frame, const cv::Mat& detail, const cv::Rect& r) {
  if (detail.empty() || detail.cols <= frame.cols || detail.rows <= frame.rows) {
    return frame(r);
  }
  const double sx = static_cast<double>(detail.cols) / frame.cols;
  const double sy = static_cast<double>(detail.rows) / frame.rows;
  const int x1 = static_cast<int>(std::floor(r.x * sx));
  const int y1 = static_cast<int>(std::floor(r.y * sy));
  const int x2 = static_cast<int>(std::ceil((r.x + r.width) * sx));
  const int y2 = static_cast<int>(std::ceil((r.y + r.height) * sy));
  const cv::Rect scaled =
      cv::Rect(x1, y1, x2 - x1, y2 - y1) & cv::Rect(0, 0, detail.cols, detail.rows);
  return scaled.area() > 0 ? detail(scaled) : frame(r);
}

// How sure the OCR is of two lines read one after the other: as sure as of the weaker line. A line
// with no characters has no confidence of its own (the OCR reports 0) and says nothing about the
// other: a single-line plate in a tall crop leaves one half empty, and its right reading was
// dropped as "confidence 0" (measured: MH05GA0511, 5 of 32 reads).
double joined_confidence(const infer::OcrResult& upper, const infer::OcrResult& lower) {
  if (alpr::clean_plate_text(upper.text).empty()) {
    return lower.conf;
  }
  if (alpr::clean_plate_text(lower.text).empty()) {
    return upper.conf;
  }
  return std::min(upper.conf, lower.conf);
}

}  // namespace

double plate_sharpness(const cv::Mat& bgr) {
  cv::Mat grey;
  cv::cvtColor(bgr, grey, cv::COLOR_BGR2GRAY);
  if (grey.rows != kOcrHeight) {
    const int width = std::max(
        1, static_cast<int>(std::lround(static_cast<double>(grey.cols) * kOcrHeight / grey.rows)));
    cv::resize(grey, grey, cv::Size(width, kOcrHeight), 0, 0,
               grey.rows > kOcrHeight ? cv::INTER_AREA : cv::INTER_LINEAR);
  }
  cv::Mat lap;
  cv::Laplacian(grey, lap, CV_64F);
  cv::Scalar mean;
  cv::Scalar stddev;
  cv::meanStdDev(lap, mean, stddev);
  return stddev[0] * stddev[0];
}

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

std::optional<PlateReader::PlateCrops> PlateReader::locate_plate(const cv::Mat& frame,
                                                                 const cv::Mat& detail,
                                                                 const alpr::IntBox& vehicle,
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

  // The plate box padded by `pad_x` of its width on each side and `pad_y` of its height above and
  // below, clipped to the vehicle crop, in frame pixels.
  const auto padded_plate = [&](double pad_x, double pad_y) {
    const int plate_pad_w = static_cast<int>((selected->x2 - selected->x1) * pad_x);
    const int plate_pad_h = static_cast<int>((selected->y2 - selected->y1) * pad_y);
    const int cx1 = std::max(0, selected->x1 - plate_pad_w);
    const int cy1 = std::max(0, selected->y1 - plate_pad_h);
    const int cx2 = std::min(vehicle_crop.cols, selected->x2 + plate_pad_w);
    const int cy2 = std::min(vehicle_crop.rows, selected->y2 + plate_pad_h);
    return cv::Rect(vx1 + cx1, vy1 + cy1, cx2 - cx1, cy2 - cy1);
  };
  // Padded sideways and up/down separately: the rows above and below a plate are not plate (bumper,
  // grille, a painted number), and the OCR reads them into the text.
  const cv::Rect ocr_rect = padded_plate(config_.plate_crop_padding, config_.plate_crop_padding_y);
  if (ocr_rect.width <= 0 || ocr_rect.height <= 0) {
    return std::nullopt;
  }
  // The plate is located on the AI frame (cheap, and what the detector was tuned on); the OCR gets
  // the same region of the larger picture.
  PlateCrops crops;
  crops.ocr = crop_region(frame, detail, ocr_rect);
  crops.gate = crops.ocr;
  if (config_.ocr_gate_crop_padding >= 0.0) {
    const cv::Rect gate_rect =
        padded_plate(config_.ocr_gate_crop_padding, config_.ocr_gate_crop_padding);
    crops.gate = crop_region(frame, detail, gate_rect);
  }
  return crops;
}

// OCR budget gates. A rejected crop does not use up the vehicle's OCR stride slot.
bool PlateReader::passes_ocr_gates(const cv::Mat& plate_crop, double& sharpness) {
  sharpness = -1.0;
  if (plate_crop.cols < config_.ocr_min_crop_w || plate_crop.rows < config_.ocr_min_crop_h) {
    stats_->count("skip_small");
    return false;
  }
  if (config_.ocr_min_sharpness > 0.0) {
    sharpness = plate_sharpness(plate_crop);
    if (sharpness < config_.ocr_min_sharpness) {
      stats_->count("skip_blur");
      return false;
    }
  }
  return true;
}

// Feeds one read into the vehicle's vote and logs every change a reader of the log needs: the vote
// starting or changing its leader ("plate status"), the lock, a relock, a re-confirmed stitch.
// Frames that change nothing write nothing.
void PlateReader::submit(alpr::VehicleState& state, const std::optional<std::string>& plate,
                         double weight) const {
  const bool was_locked = state.plates.locked().has_value();
  const bool was_reverifying = state.plates.needs_reverify();
  const std::string before = state.plates.locked().value_or("");
  const alpr::PlateStatus status_before = alpr::plate_status(state.plates);
  const alpr::PlateVote* lead = alpr::leading_vote(state.plates);
  const std::string leader_before = lead != nullptr ? lead->plate : std::string();

  const auto outcome = state.plates.submit(plate, weight, config_);

  if (outcome.relocked) {
    state.has_plate = false;  // re-publish with the corrected plate
    core::LogFields fields = vehicle_log_fields(state, config_);
    fields.emplace_back("previous_plate", before);
    kLog.info("plate relocked", fields);
  } else if (!was_locked && outcome.locked) {
    kLog.info("plate locked", vehicle_log_fields(state, config_));
  } else if (was_reverifying && !state.plates.needs_reverify() && !state.plates.split_pending()) {
    kLog.info("plate re-confirmed after track stitch", vehicle_log_fields(state, config_));
  } else if (alpr::plate_status(state.plates) == alpr::PlateStatus::kVoting) {
    lead = alpr::leading_vote(state.plates);
    const bool leader_changed = lead != nullptr && lead->plate != leader_before;
    if (status_before != alpr::PlateStatus::kVoting || leader_changed) {
      kLog.info("plate status", vehicle_log_fields(state, config_));
    }
  }
}

int two_line_split_row(const cv::Mat& bgr) {
  constexpr double kBandLow = 0.3;   // the gap is looked for between these fractions of the
  constexpr double kBandHigh = 0.7;  // height; the plate's border lines lie outside the band
  const int middle = bgr.rows / 2;
  const int first = static_cast<int>(static_cast<double>(bgr.rows) * kBandLow);
  const int last = static_cast<int>(static_cast<double>(bgr.rows) * kBandHigh);
  if (bgr.cols < 2 || last <= first) {
    return middle;
  }
  cv::Mat grey;
  cv::cvtColor(bgr, grey, cv::COLOR_BGR2GRAY);
  // How much each row changes from one column to the next: characters make a row busy, the gap
  // between the two lines (and the plate's background) leaves it quiet, whatever the colours.
  cv::Mat change;
  cv::absdiff(grey(cv::Rect(0, 0, grey.cols - 1, grey.rows)),
              grey(cv::Rect(1, 0, grey.cols - 1, grey.rows)), change);
  cv::Mat per_row;
  cv::reduce(change, per_row, 1, cv::REDUCE_SUM, CV_32S);
  int best = middle;
  std::int32_t quietest = per_row.at<std::int32_t>(middle);
  std::int32_t busiest = quietest;
  for (int row = first; row <= last; ++row) {
    const std::int32_t busy = per_row.at<std::int32_t>(row);
    const bool nearer = std::abs(row - middle) < std::abs(best - middle);
    if (busy < quietest || (busy == quietest && nearer)) {
      best = row;
      quietest = busy;
    }
    busiest = std::max(busiest, busy);
  }
  // The gap is the run of rows about as quiet as the quietest one; the cut goes through its middle
  // so both lines keep an equal margin (a line cut at its character tops reads worse).
  constexpr std::int32_t kQuietFraction = 10;
  const std::int32_t quiet = quietest + (busiest - quietest) / kQuietFraction;
  int top = best;
  while (top > first && per_row.at<std::int32_t>(top - 1) <= quiet) {
    --top;
  }
  int bottom = best;
  while (bottom < last && per_row.at<std::int32_t>(bottom + 1) <= quiet) {
    ++bottom;
  }
  if (top == first && bottom == last) {
    return middle;  // no gap anywhere in the band: cut in half
  }
  return (top + bottom) / 2;
}

// Two-line plates (motorcycles, autos: "AP39" above "HX3636"): the OCR model reads one line, so a
// crop narrower than PLATE_TWO_LINE_MAX_ASPECT whose single-line reading is not a valid plate is
// also read as its two lines joined, cut at the gap between them (two_line_split_row). A valid
// single-line reading is always kept and costs no extra OCR run. Measured before this: the halves
// overlapped, so the top half carried the tops of the lower line and the joins gained characters
// (TG07AS5991, TG07AL5559 for TG07Y5599), and a more confident join replaced a right single-line
// reading.
infer::OcrResult PlateReader::read_text(const cv::Mat& crop) {
  infer::OcrResult single = recognizer_->recognize(crop);
  const double limit = config_.plate_two_line_max_aspect;
  if (limit <= 0.0 || crop.rows < kMinTwoLineHeight ||
      static_cast<double>(crop.cols) >= limit * static_cast<double>(crop.rows) ||
      rules_.resolve(alpr::clean_plate_text(single.text)).has_value()) {
    return single;
  }
  const int split = two_line_split_row(crop);
  const infer::OcrResult upper = recognizer_->recognize(crop(cv::Rect(0, 0, crop.cols, split)));
  const infer::OcrResult lower =
      recognizer_->recognize(crop(cv::Rect(0, split, crop.cols, crop.rows - split)));
  infer::OcrResult joined{upper.text + lower.text, joined_confidence(upper, lower)};
  if (rules_.resolve(alpr::clean_plate_text(joined.text)).has_value()) {
    stats_->count("two_line");
    return joined;
  }
  return single;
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
      text_read = read_text(plate_crop);
    }
    const std::string clean = alpr::clean_plate_text(text_read.text);

    // Preserve the best available OCR candidate for the Review Queue.
    // This does not change plate validation, voting or locking.
    if (static_cast<int>(clean.size()) >= config_.min_ocr_text_len &&
        std::isfinite(text_read.conf) &&
        text_read.conf > 0.0 &&
        (state.ocr_candidate.empty() ||
         text_read.conf > state.ocr_candidate_confidence)) {
      state.ocr_candidate = clean;
      state.ocr_candidate_confidence = text_read.conf;
    }

    if (static_cast<int>(clean.size()) >= config_.min_ocr_text_len &&
        text_read.conf >= config_.ocr_min_conf) {
      const std::optional<alpr::PlateRead> resolved = rules_.resolve(clean);
      // Kept for the character-level agreement even when it is not a valid plate on its own: noisy
      // reads still carry most of the right characters (try_consensus).
      state.consensus.add(clean, text_read.conf, resolved.has_value());
      if (!resolved) {
        if (core::log_enabled(core::LogLevel::kDebug)) {
          core::LogFields f = who;
          f.emplace_back("text", clean);
          f.emplace_back("conf", std::to_string(text_read.conf));
          f.emplace_back("crop",
                         std::to_string(plate_crop.cols) + "x" + std::to_string(plate_crop.rows));
          kLog.debug("OCR read rejected (not a plate)", f);
        }
        submit(state, std::nullopt, 0.0);
        return;
      }
      if (core::log_enabled(core::LogLevel::kDebug)) {
        core::LogFields f = who;
        f.emplace_back("text", clean);
        f.emplace_back("plate", resolved->plate);
        f.emplace_back("conf", std::to_string(text_read.conf));
        f.emplace_back("edits", std::to_string(resolved->edits));
        f.emplace_back("sharpness", std::to_string(sharpness));
        f.emplace_back("crop",
                       std::to_string(plate_crop.cols) + "x" + std::to_string(plate_crop.rows));
        kLog.debug("OCR read", f);
      }
      submit(state, resolved->plate,
             text_read.conf * std::pow(config_.plate_edit_penalty, resolved->edits));
      return;
    }
  } catch (const infer::InferenceError& e) {
    ++ocr_failures_;
    core::LogFields f = who;
    f.emplace_back("failures", std::to_string(ocr_failures_));
    kLog.warn(std::string("OCR failed: ") + e.what(), f);
  }
  submit(state, std::nullopt, 0.0);
}

void PlateReader::read(const cv::Mat& frame, const alpr::IntBox& vehicle, alpr::VehicleState& state,
                       const cv::Mat& detail) {
  const std::optional<PlateCrops> crops = locate_plate(frame, detail, vehicle, state);
  if (!crops) {
    return;
  }
  double sharpness = -1.0;
  if (!passes_ocr_gates(crops->gate, sharpness)) {
    return;
  }
  state.last_ocr_frame = state.frames_seen;
  ++state.ocr_reads;
  recognise_and_vote(crops->ocr, sharpness, state);
  try_consensus(state);
}

// Exact votes need the same string read PLATE_MIN_AGREEING_READS times; OCR noise (one extra or
// missing character, a look-alike) can keep that from ever happening although every character was
// read correctly several times. Once the exact vote has stalled (PLATE_CONSENSUS_MIN_READS valid
// reads and still no lock), the valid plate closest to all of the vehicle's reads (PlateConsensus)
// may lock instead, under alpr::consensus_lockable: a lock is permanent, so an undecided vehicle
// waits for more reads.
void PlateReader::try_consensus(alpr::VehicleState& state) const {
  const int min_reads = config_.plate_consensus_min_reads;
  if (min_reads <= 0 || state.plates.locked() ||
      state.consensus.valid_reads() < static_cast<std::size_t>(min_reads)) {
    return;
  }
  const auto choice = state.consensus.choose(rules_, kConsensusMaxEdits);
  if (!choice || !alpr::consensus_lockable(*choice, state.consensus, config_)) {
    return;
  }
  // Every character must have most of the reads behind it: a typo that only some reads made never
  // locks (on site, 2026-11-06, AP28B2586 and AP29B2588 locked among reads of AP29BX2586).
  const double agreement = state.consensus.weakest_agreement(choice->plate);
  if (agreement <= kConsensusMinAgreement) {
    return;
  }
  state.plates.lock_by_consensus(choice->plate, choice->near_weight,
                                 static_cast<int>(choice->near));
  core::LogFields fields = vehicle_log_fields(state, config_);
  fields.emplace_back("near_reads", std::to_string(choice->near));
  fields.emplace_back("supporting_reads", std::to_string(choice->supporting) + "/" +
                                              std::to_string(state.consensus.size()));
  fields.emplace_back("cost", two_decimals(choice->cost));
  fields.emplace_back("agreement", two_decimals(agreement));
  fields.emplace_back("next_best_cost", choice->has_runner_up ? two_decimals(choice->runner_up_cost)
                                                              : std::string("-"));
  kLog.info("plate locked by consensus", fields);
}

}  // namespace sentinel::pipeline
