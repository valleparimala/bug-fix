#include "PlateText.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <utility>
#include <vector>

namespace sentinel::alpr {
namespace {

constexpr std::size_t kStandardPlateLength = 10;

bool is_digit_position(std::size_t i) {
  return i == 2 || i == 3 || i == 6 || i == 7 || i == 8 || i == 9;
}
bool is_letter_position(std::size_t i) { return i == 0 || i == 1 || i == 4 || i == 5; }

char to_digit(char c) {
  switch (c) {
    case 'O':
      return '0';
    case 'I':
      return '1';
    case 'B':
      return '8';
    case 'S':
      return '5';
    case 'Z':
      return '2';
    case 'G':
      return '6';
    default:
      return c;
  }
}

char to_letter(char c) {
  switch (c) {
    case '0':
      return 'O';
    case '1':
      return 'I';
    case '5':
      return 'S';
    case '8':
      return 'B';
    case '2':
      return 'Z';
    case '6':
      return 'G';
    default:
      return c;
  }
}

}  // namespace

bool is_indian_plate(std::string_view text) {
  static const std::regex pattern(R"(^[A-Z]{2}[0-9]{1,2}[A-Z]{1,3}[0-9]{4}$)");
  return std::regex_match(text.begin(), text.end(), pattern);
}

std::string clean_plate_text(std::string_view raw) {
  std::string out;
  out.reserve(raw.size());
  for (const char ch : raw) {
    const auto c = static_cast<unsigned char>(ch);
    if (c < 0x80 && std::isalnum(c) != 0) {
      out.push_back(static_cast<char>(std::toupper(c)));
    }
  }
  return out;
}

std::string sanitize_plate_text(std::string text) {
  if (text.size() != kStandardPlateLength) {
    return text;
  }
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (is_digit_position(i)) {
      text[i] = to_digit(text[i]);
    } else if (is_letter_position(i)) {
      text[i] = to_letter(text[i]);
    }
  }
  return text;
}

namespace {

// Layout-aware correction tables (demo_paddle.py _LAYOUT_TO_DIGIT / _LAYOUT_TO_LETTER).
char layout_digit(char c, bool& ok) {
  ok = true;
  switch (c) {
    case 'O':
    case 'D':
    case 'Q':
      return '0';
    case 'I':
    case 'L':
      return '1';
    case 'B':
      return '8';
    case 'S':
      return '5';
    case 'Z':
      return '2';
    case 'G':
      return '6';
    default:
      ok = false;
      return c;
  }
}

char layout_letter(char c, bool& ok) {
  ok = true;
  switch (c) {
    case '0':
      return 'O';
    case '1':
      return 'I';
    case '8':
      return 'B';
    case '5':
      return 'S';
    case '2':
      return 'Z';
    case '6':
      return 'G';
    case '4':
      return 'A';
    default:
      ok = false;
      return c;
  }
}

bool is_ascii_digit(char c) { return c >= '0' && c <= '9'; }
bool is_ascii_alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

struct Layout {
  std::string slots;  // 'L' letter, 'D' digit
  bool bh;
  bool one_digit_district{false};  // only for PLATE_ONE_DIGIT_DISTRICT_STATES
};

// State code, 2-digit district (or 1 digit with PLATE_ONE_DIGIT_DISTRICT: DL1CAB1234), series,
// number. Ordered so ties prefer the most common layout: a 2-digit district, then a 2-letter series
// and a 4-digit number (the archiver's internal/plate/plate.go reads districts the same way).
std::vector<Layout> plate_layouts(std::size_t n, bool allow_bh, bool one_digit_district) {
  std::vector<Layout> layouts;
  for (const std::size_t district_len : {2U, 1U}) {
    if (district_len == 1U && !one_digit_district) {
      continue;
    }
    for (const std::size_t series_len : {2U, 1U, 3U}) {
      for (const std::size_t number_len : {4U, 3U, 2U, 1U}) {
        if (2 + district_len + series_len + number_len == n) {
          layouts.push_back({"LL" + std::string(district_len, 'D') + std::string(series_len, 'L') +
                                 std::string(number_len, 'D'),
                             false, district_len == 1U});
        }
      }
    }
  }
  if (allow_bh) {
    for (const std::size_t suffix_len : {2U, 1U}) {
      if (8 + suffix_len == n) {
        layouts.push_back({"DDLLDDDD" + std::string(suffix_len, 'L'), true});
      }
    }
  }
  return layouts;
}

// Returns false when a character cannot take its slot type.
bool apply_layout(std::string_view text, const std::string& slots, std::string& out, int& subs) {
  out.clear();
  subs = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    bool ok = false;
    if (slots[i] == 'D') {
      if (is_ascii_digit(ch)) {
        out.push_back(ch);
        continue;
      }
      const char fixed = layout_digit(ch, ok);
      if (!ok) {
        return false;
      }
      out.push_back(fixed);
    } else {
      if (is_ascii_alpha(ch)) {
        out.push_back(ch);
        continue;
      }
      const char fixed = layout_letter(ch, ok);
      if (!ok) {
        return false;
      }
      out.push_back(fixed);
    }
    ++subs;
  }
  return true;
}

const std::set<std::string, std::less<>>& state_codes() {
  static const std::set<std::string, std::less<>> codes = {
      "AN", "AP", "AR", "AS", "BR", "CG", "CH", "DD", "DL", "DN", "GA", "GJ", "HP", "HR",
      "JH", "JK", "KA", "KL", "LA", "LD", "MH", "ML", "MN", "MP", "MZ", "NL", "OD", "OR",
      "PB", "PY", "RJ", "SK", "TG", "TN", "TR", "TS", "UA", "UK", "UP", "WB"};
  return codes;
}

// "DL, GJ" -> {"DL", "GJ"}: upper-case two-letter codes separated by commas and/or spaces.
std::set<std::string, std::less<>> parse_state_list(std::string_view list) {
  std::set<std::string, std::less<>> codes;
  std::string code;
  for (const char ch : list) {
    if (is_ascii_alpha(ch)) {
      code.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
      continue;
    }
    if (!code.empty()) {
      codes.insert(code);
      code.clear();
    }
  }
  if (!code.empty()) {
    codes.insert(code);
  }
  return codes;
}

// re.match semantics: anchored at the start only (the default pattern anchors the end itself).
bool match_from_start(const std::regex& re, const std::string& s) {
  std::smatch m;
  return std::regex_search(s, m, re, std::regex_constants::match_continuous);
}

}  // namespace

PlateRules::PlateRules(const core::AppConfig& cfg)
    : pattern_(cfg.plate_regex),
      positional_fix_(cfg.plate_positional_fix),
      allow_bh_(cfg.plate_allow_bh),
      one_digit_district_(cfg.plate_one_digit_district),
      one_digit_states_(parse_state_list(cfg.plate_one_digit_district_states)),
      validate_state_(cfg.plate_validate_state_code),
      max_trim_(std::max(0, cfg.plate_max_trim)) {}

bool PlateRules::is_valid(const std::string& plate, bool is_bh) const {
  static const std::regex bh_pattern(R"(^[0-9]{2}BH[0-9]{4}[A-Z]{1,2}$)");
  if (is_bh) {
    return std::regex_match(plate, bh_pattern);
  }
  if (!match_from_start(pattern_, plate)) {
    return false;
  }
  return !validate_state_ || state_codes().count(std::string_view(plate).substr(0, 2)) > 0;
}

std::optional<PlateRead> PlateRules::normalize(std::string_view text) const {
  std::optional<PlateRead> best;
  std::string plate;
  for (int lead = 0; lead <= max_trim_; ++lead) {
    for (int trail = 0; trail <= max_trim_ - lead; ++trail) {
      const auto len = static_cast<int>(text.size());
      if (len - trail <= lead) {
        continue;  // empty: no layout fits
      }
      const std::string_view sub =
          text.substr(static_cast<std::size_t>(lead), static_cast<std::size_t>(len - trail - lead));
      for (const Layout& layout : plate_layouts(sub.size(), allow_bh_, one_digit_district_)) {
        int subs = 0;
        if (!apply_layout(sub, layout.slots, plate, subs) || !is_valid(plate, layout.bh)) {
          continue;
        }
        // A 1-digit district only where the state really issues them: elsewhere the layout would
        // turn a read that dropped a digit (AP3HX3636 for AP39HX3636) into a "valid" plate.
        if (layout.one_digit_district &&
            one_digit_states_.count(std::string_view(plate).substr(0, 2)) == 0) {
          continue;
        }
        const int edits = subs + lead + trail;
        if (!best || edits < best->edits) {
          best = PlateRead{plate, edits};
        }
      }
    }
  }
  return best;
}

std::optional<PlateRead> PlateRules::resolve(std::string_view clean_text) const {
  if (positional_fix_) {
    return normalize(clean_text);
  }
  std::string fixed = sanitize_plate_text(std::string(clean_text));
  if (match_from_start(pattern_, fixed)) {
    return PlateRead{std::move(fixed), 0};
  }
  return std::nullopt;
}

int plate_edit_distance(std::string_view a, std::string_view b) {
  std::vector<int> prev(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) {
    prev[j] = static_cast<int>(j);
  }
  for (std::size_t i = 1; i <= a.size(); ++i) {
    std::vector<int> cur(b.size() + 1);
    cur[0] = static_cast<int>(i);
    for (std::size_t j = 1; j <= b.size(); ++j) {
      cur[j] =
          std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] != b[j - 1] ? 1 : 0)});
    }
    prev = std::move(cur);
  }
  return prev[b.size()];
}

}  // namespace sentinel::alpr
