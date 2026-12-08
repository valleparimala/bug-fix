#include "OcrBudget.h"

namespace sentinel::alpr {

std::optional<const char*> ocr_skip_reason(const VehicleState& state, const core::AppConfig& cfg) {
  const int cap = cfg.ocr_max_reads_per_track;
  if (cap > 0 && state.ocr_reads >= cap) {
    return "cap";
  }
  const int since_last = state.frames_seen - state.last_ocr_frame;
  if (state.plates.locked() && !state.plates.needs_reverify()) {
    const int every_n = cfg.ocr_after_lock_every_n;
    if (every_n > 0 && since_last >= every_n) {
      return std::nullopt;
    }
    return "lock";
  }
  if (state.ocr_reads > 0 && since_last < cfg.ocr_every_n_frames) {
    return "stride";
  }
  return std::nullopt;
}

bool plate_attempt_due(VehicleState& state, const core::AppConfig& cfg, double box_area) {
  const int budget = cfg.plate_attempts_budget;
  if (budget <= 0) {
    return true;
  }
  // An approaching vehicle grows; its plate is getting readable, so it earns a fresh budget.
  if (state.plate_budget_area <= 0.0 ||
      box_area >= state.plate_budget_area * cfg.plate_attempts_reset_growth) {
    state.plate_attempts = 0;
    state.plate_budget_area = box_area;
  }
  if (state.plate_attempts < budget) {
    return true;
  }
  return state.frames_seen - state.last_plate_attempt_frame >= cfg.plate_attempts_slow_every_n;
}

void record_plate_attempt(VehicleState& state) noexcept {
  ++state.plate_attempts;
  state.last_plate_attempt_frame = state.frames_seen;
}

}  // namespace sentinel::alpr
