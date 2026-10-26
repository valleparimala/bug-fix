#include "alpr/OcrBudget.hpp"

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

}  // namespace sentinel::alpr
