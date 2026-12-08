#pragma once
// Reads the plate of one vehicle in one frame: crop the vehicle, find the plate, apply the OCR
// budget gates, run OCR, correct and validate the text, and feed the vehicle's plate vote
// (ports `process_cascaded_alpr`). Knows nothing about tracking, identities or publishing.

#include <cstddef>
#include <memory>
#include <opencv2/core.hpp>
#include <optional>
#include <string>

#include "BackendRegistry.h"
#include "Config.h"
#include "IObjectDetector.h"
#include "ITextRecognizer.h"
#include "Log.h"
#include "PipelineStats.h"
#include "PlateText.h"
#include "VehicleState.h"

namespace sentinel::pipeline {

// How sharp a plate crop is: the variance of its Laplacian, measured after the crop is brought to
// the OCR's own input height (48 px), so the score does not depend on how many pixels the plate
// happens to have (a detail-picture crop and an AI-frame crop of the same plate score alike).
[[nodiscard]] double plate_sharpness(const cv::Mat& bgr);

// The row at which a two-line plate crop is cut into its lines: the middle of the gap between the
// lines of characters, found within the middle band of the crop (30 % to 70 % of its height) as
// the run of rows whose pixels change least from one column to the next, whatever the plate's
// colours. A crop with no gap is cut in half. The crop must be at least 16 rows.
[[nodiscard]] int two_line_split_row(const cv::Mat& bgr);

class PlateReader {
 public:
  // `config` must outlive the reader.
  PlateReader(const core::AppConfig& config, std::unique_ptr<infer::IObjectDetector> plate_detector,
              std::unique_ptr<infer::ITextRecognizer> recognizer,
              std::shared_ptr<PipelineStats> stats);

  // Updates `state` (OCR counters and plate votes) from this frame. A failed model call is logged
  // and counted, never thrown: one bad crop must not take the stream down. `vehicle` is in `frame`
  // pixels. The plate is found on `frame`; when `detail` (the same picture, larger) is given, the
  // image handed to the OCR is cropped from it, so the characters keep their pixels.
  void read(const cv::Mat& frame, const alpr::IntBox& vehicle, alpr::VehicleState& state,
            const cv::Mat& detail = cv::Mat());

  [[nodiscard]] std::size_t ocr_failures() const noexcept { return ocr_failures_; }

 private:
  // One located plate: what the OCR reads, and what the OCR gates judge (the same picture unless
  // OCR_GATE_CROP_PADDING is set). Both are views of the frame or detail picture, not copies.
  struct PlateCrops {
    cv::Mat ocr;
    cv::Mat gate;
  };

  [[nodiscard]] std::optional<PlateCrops> locate_plate(const cv::Mat& frame, const cv::Mat& detail,
                                                       const alpr::IntBox& vehicle,
                                                       const alpr::VehicleState& state);
  [[nodiscard]] bool passes_ocr_gates(const cv::Mat& plate_crop, double& sharpness);
  void recognise_and_vote(const cv::Mat& plate_crop, double sharpness, alpr::VehicleState& state);
  void submit(alpr::VehicleState& state, const std::optional<std::string>& plate,
              double weight) const;
  void try_consensus(alpr::VehicleState& state) const;
  [[nodiscard]] infer::OcrResult read_text(const cv::Mat& crop);

  // A crop lower than this cannot hold two readable lines of characters.
  static constexpr int kMinTwoLineHeight = 16;

  // A read supports the agreed plate when it is at most this many edits away from it (2 let reads
  // of the true plate support a typo of it: on site, 2026-11-06).
  static constexpr int kConsensusMaxEdits = 1;
  // Every character of a consensus plate must be backed by more than this share of the reads.
  static constexpr double kConsensusMinAgreement = 0.5;

  const core::AppConfig& config_;
  std::unique_ptr<infer::IObjectDetector> plate_detector_;
  std::unique_ptr<infer::ITextRecognizer> recognizer_;
  std::shared_ptr<PipelineStats> stats_;
  alpr::PlateRules rules_;
  std::size_t ocr_failures_{0};
};

}  // namespace sentinel::pipeline
