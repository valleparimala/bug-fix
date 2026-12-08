#pragma once
// Typed reads from an injected environment lookup (same rules as pydantic-settings used for the
// Python worker's config: bool accepts 1/0/true/false/yes/no/on/off/t/f/y/n, case-insensitive).
// Shared by AppConfig and the edge service configuration.

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string>
#include <string_view>
#include <system_error>

#include "Config.h"

namespace sentinel::core {

class EnvReader {
 public:
  explicit EnvReader(const EnvLookup& lookup) : lookup_(lookup) {}

  // Each `read` leaves `out` untouched when the variable is not set; the variable name is the
  // upper-cased `field`. Throws ConfigError when a value cannot be parsed.
  void read(std::string_view field, std::string& out) const {
    if (const auto v = lookup_(upper(field))) {
      out = *v;
    }
  }

  void read(std::string_view field, bool& out) const {
    const auto v = lookup_(upper(field));
    if (!v) {
      return;
    }
    std::string s = trim(*v);
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (s == "1" || s == "true" || s == "t" || s == "yes" || s == "y" || s == "on") {
      out = true;
    } else if (s == "0" || s == "false" || s == "f" || s == "no" || s == "n" || s == "off") {
      out = false;
    } else {
      bad_value(upper(field), *v, "bool");
    }
  }

  void read(std::string_view field, int& out) const { parse_number(field, out, "int"); }
  void read(std::string_view field, double& out) const { parse_number(field, out, "float"); }

  [[nodiscard]] std::optional<std::string> raw(std::string_view field) const {
    return lookup_(upper(field));
  }

 private:
  static std::string upper(std::string_view name) {
    std::string out(name);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
  }

  static std::string trim(std::string_view s) {
    const auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && is_space(static_cast<unsigned char>(s.front()))) {
      s.remove_prefix(1);
    }
    while (!s.empty() && is_space(static_cast<unsigned char>(s.back()))) {
      s.remove_suffix(1);
    }
    return std::string(s);
  }

  [[noreturn]] static void bad_value(const std::string& var, const std::string& value,
                                     const char* want) {
    throw ConfigError(var + ": cannot parse '" + value + "' as " + want);
  }

  template <typename T>
  void parse_number(std::string_view field, T& out, const char* kind) const {
    const auto v = lookup_(upper(field));
    if (!v) {
      return;
    }
    const std::string s = trim(*v);
    T parsed{};
    const char* first = s.data();
    // std::from_chars takes a [first, last) pointer range.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    const char* last = first + s.size();
    const auto [ptr, ec] = std::from_chars(first, last, parsed);
    if (ec != std::errc{} || ptr != last || s.empty()) {
      bad_value(upper(field), *v, kind);
    }
    out = parsed;
  }

  const EnvLookup& lookup_;
};

}  // namespace sentinel::core
