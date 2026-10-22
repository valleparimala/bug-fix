#pragma once
// Phase 1: plate text rules. Ports INDIAN_PLATE_PATTERN, the isalnum/upper cleaning and
// `sanitize_plate_text` from demo_paddle.py.

#include <string>
#include <string_view>

namespace sentinel::alpr {

// ^[A-Z]{2}[0-9]{1,2}[A-Z]{1,3}[0-9]{4}$
[[nodiscard]] bool is_indian_plate(std::string_view text);

// Keeps ASCII letters/digits only and upper-cases them.
[[nodiscard]] std::string clean_plate_text(std::string_view raw);

// Position-aware OCR confusion fix (O<->0, I<->1, ...) for the standard 10-character plate.
// Any other length is returned unchanged.
[[nodiscard]] std::string sanitize_plate_text(std::string text);

}  // namespace sentinel::alpr
