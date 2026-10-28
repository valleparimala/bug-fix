#pragma once
// Reads the plate of one vehicle in one frame: crop the vehicle, find the plate, apply the OCR
// budget gates, run OCR, correct and validate the text, and feed the vehicle's plate vote
// (ports `process_cascaded_alpr`). Knows nothing about tracking, identities or publishing.

#include <cstddef>
#include <memory>
#include <opencv2/core.hpp>
#include <optional>
#include <string>

#include "alpr/PlateText.h"
#include "alpr/VehicleState.h"
#include "core/Config.h"
#include "core/Log.h"
#include "infer/BackendRegistry.h"
#include "interfaces/IObjectDetector.h"
#include "interfaces/ITextRecognizer.h"
#include "pipeline/PipelineStats.h"

namespace sentinel::pipeline {

class PlateReader {
 public:
  // `config` must outlive the reader.
  PlateReader(const core::AppConfig& config, std::unique_ptr<infer::IObjectDetector> plate_detector,
              std::unique_ptr<infer::ITextRecognizer> recognizer,
              std::shared_ptr<PipelineStats> stats);

  // Updates `state` (OCR counters and plate votes) from this frame. A failed model call is logged
  // and counted, never thrown: one bad crop must not take the stream down.
  void read(const cv::Mat& frame, const alpr::IntBox& vehicle, alpr::VehicleState& state);

  [[nodiscard]] std::size_t ocr_failures() const noexcept { return ocr_failures_; }

 private:
  [[nodiscard]] std::optional<cv::Mat> locate_plate(const cv::Mat& frame,
                                                    const alpr::IntBox& vehicle,
                                                    const alpr::VehicleState& state);
  [[nodiscard]] bool passes_ocr_gates(const cv::Mat& plate_crop, double& sharpness);
  void recognise_and_vote(const cv::Mat& plate_crop, double sharpness, alpr::VehicleState& state);
  void submit(alpr::VehicleState& state, const core::LogFields& who,
              const std::optional<std::string>& plate, double weight) const;

  const core::AppConfig& config_;
  std::unique_ptr<infer::IObjectDetector> plate_detector_;
  std::unique_ptr<infer::ITextRecognizer> recognizer_;
  std::shared_ptr<PipelineStats> stats_;
  alpr::PlateRules rules_;
  std::size_t ocr_failures_{0};
};

}  // namespace sentinel::pipeline
