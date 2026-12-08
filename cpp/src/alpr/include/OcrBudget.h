#pragma once
// Decides whether stage 2 + OCR run for a vehicle on this frame (ports `ocr_skip_reason`).

#include <optional>

#include "Config.h"
#include "VehicleState.h"

namespace sentinel::alpr {

// "cap" (OCR_MAX_READS_PER_TRACK reached), "lock" (plate locked, OCR_AFTER_LOCK_EVERY_N not due) or
// "stride" (OCR_EVERY_N_FRAMES not due); nullopt = run OCR.
[[nodiscard]] std::optional<const char*> ocr_skip_reason(const VehicleState& state,
                                                         const core::AppConfig& cfg);

// Plate-detector budget of a vehicle whose plate is not locked. On real footage the plate detector
// (not the OCR, which most crops never reach) costs the most: every unlocked vehicle ran it on
// every frame. A vehicle gets PLATE_ATTEMPTS_BUDGET runs at full rate, then one every
// PLATE_ATTEMPTS_SLOW_EVERY_N of its frames; when its box area has grown by
// PLATE_ATTEMPTS_RESET_GROWTH since the budget started (it is approaching), a new budget starts.
// It slows down, never stops: a plate that becomes readable is still read. `box_area` in pixels.
// Budget 0 = off (always due).
[[nodiscard]] bool plate_attempt_due(VehicleState& state, const core::AppConfig& cfg,
                                     double box_area);

// Counts a plate-detector run made under the budget above.
void record_plate_attempt(VehicleState& state) noexcept;

}  // namespace sentinel::alpr
