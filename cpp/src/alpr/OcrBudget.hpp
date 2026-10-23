#pragma once
// Decides whether stage 2 + OCR run for a vehicle on this frame (ports `ocr_skip_reason`).

#include <optional>

#include "alpr/VehicleState.hpp"
#include "core/Config.hpp"

namespace sentinel::alpr {

// "cap" (OCR_MAX_READS_PER_TRACK reached), "lock" (plate locked, OCR_AFTER_LOCK_EVERY_N not due) or
// "stride" (OCR_EVERY_N_FRAMES not due); nullopt = run OCR.
[[nodiscard]] std::optional<const char*> ocr_skip_reason(const VehicleState& state,
                                                         const core::AppConfig& cfg);

}  // namespace sentinel::alpr
