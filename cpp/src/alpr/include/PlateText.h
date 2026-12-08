#pragma once
// Phase 1: plate text rules. Ports INDIAN_PLATE_PATTERN, the isalnum/upper cleaning and
// `sanitize_plate_text` from demo_paddle.py.

#include <functional>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>

#include "Config.h"

namespace sentinel::alpr {

// ^[A-Z]{2}[0-9]{1,2}[A-Z]{1,3}[0-9]{4}$
[[nodiscard]] bool is_indian_plate(std::string_view text);

// Keeps ASCII letters/digits only and upper-cases them.
[[nodiscard]] std::string clean_plate_text(std::string_view raw);

// Position-aware OCR confusion fix (O<->0, I<->1, ...) for the standard 10-character plate.
// Any other length is returned unchanged.
[[nodiscard]] std::string sanitize_plate_text(std::string text);

struct PlateRead {
  std::string plate;
  int edits{0};  // characters corrected or trimmed to get a valid plate
};

// Plate validation + correction configured by AppConfig (PLATE_REGEX, PLATE_POSITIONAL_FIX,
// PLATE_ALLOW_BH, PLATE_VALIDATE_STATE_CODE, PLATE_MAX_TRIM). Ports `resolve_plate_read`,
// `normalize_plate` and their helpers from demo_paddle.py.
class PlateRules {
 public:
  explicit PlateRules(const core::AppConfig& cfg);

  // The cheapest valid reading of an upper-case alphanumeric OCR string, or nullopt when it cannot
  // be turned into a plate. Layout-aware: tries every Indian plate layout that fits the length
  // (after trimming up to PLATE_MAX_TRIM stray characters) and coerces each character to its slot
  // type (letter / digit).
  [[nodiscard]] std::optional<PlateRead> resolve(std::string_view clean_text) const;

 private:
  [[nodiscard]] bool is_valid(const std::string& plate, bool is_bh) const;
  [[nodiscard]] std::optional<PlateRead> normalize(std::string_view text) const;

  std::regex pattern_;
  bool positional_fix_;
  bool allow_bh_;
  bool one_digit_district_;
  std::set<std::string, std::less<>> one_digit_states_;  // PLATE_ONE_DIGIT_DISTRICT_STATES
  bool validate_state_;
  int max_trim_;
};

// Levenshtein distance between two plate strings.
[[nodiscard]] int plate_edit_distance(std::string_view a, std::string_view b);

}  // namespace sentinel::alpr
