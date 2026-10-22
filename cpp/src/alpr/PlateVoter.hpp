#pragma once
// Phase 2: plate voting. Ports `get_smoothed_plate` (state lived in VehicleState in Python).

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/Config.hpp"

namespace sentinel::alpr {

// Accumulates OCR confidence per valid plate string and locks the winner once its total
// reaches `plate_lock_score`. Once locked, the answer never changes.
class PlateVoter {
 public:
  // `new_read` empty = no new OCR result this frame. Returns the locked plate, or nullopt.
  std::optional<std::string> submit(std::string_view new_read, double ocr_conf,
                                    const core::AppConfig& cfg);

  [[nodiscard]] const std::optional<std::string>& locked() const noexcept { return locked_; }

  // Accumulated confidence per candidate plate, in first-seen order (diagnostics and tests).
  [[nodiscard]] const std::vector<std::pair<std::string, double>>& candidates() const noexcept {
    return candidates_;
  }

 private:
  // Insertion-ordered so ties resolve to the earliest candidate, as Python dicts do.
  std::vector<std::pair<std::string, double>> candidates_;
  std::optional<std::string> locked_;
};

}  // namespace sentinel::alpr
