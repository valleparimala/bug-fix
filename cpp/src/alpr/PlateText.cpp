#include "alpr/PlateText.hpp"

#include <cctype>
#include <regex>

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
  if (text.size() != kStandardPlateLength) return text;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (is_digit_position(i)) {
      text[i] = to_digit(text[i]);
    } else if (is_letter_position(i)) {
      text[i] = to_letter(text[i]);
    }
  }
  return text;
}

}  // namespace sentinel::alpr
