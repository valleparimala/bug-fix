#include "alpr/PlateVoter.hpp"

#include <algorithm>

#include "alpr/PlateText.hpp"

namespace sentinel::alpr {

std::optional<std::string> PlateVoter::submit(std::string_view new_read, double ocr_conf,
                                              const core::AppConfig& cfg) {
  if (locked_) return locked_;

  if (!new_read.empty() && ocr_conf >= cfg.ocr_min_conf && is_indian_plate(new_read)) {
    auto it = std::find_if(candidates_.begin(), candidates_.end(),
                           [&](const auto& c) { return c.first == new_read; });
    if (it == candidates_.end()) {
      candidates_.emplace_back(std::string(new_read), 0.0);
      it = std::prev(candidates_.end());
    }
    it->second += ocr_conf;
  }

  if (candidates_.empty()) return std::nullopt;

  const auto best =
      std::max_element(candidates_.begin(), candidates_.end(),
                       [](const auto& a, const auto& b) { return a.second < b.second; });
  // max_element returns the first of equal maxima, matching Python's max() over dict keys.
  if (best->second >= cfg.plate_lock_score) {
    locked_ = best->first;
    return locked_;
  }
  return std::nullopt;
}

}  // namespace sentinel::alpr
