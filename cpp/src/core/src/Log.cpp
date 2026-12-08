#include "Log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <exception>
#include <iostream>
#include <mutex>
#include <nlohmann/json.hpp>

namespace sentinel::core {
namespace {

std::atomic<LogLevel> g_level{LogLevel::kInfo};
std::atomic<LogFormat> g_format{LogFormat::kText};
std::mutex g_mutex;
std::function<void(const std::string&)> g_sink;  // guarded by g_mutex

const char* level_name(LogLevel l) {
  switch (l) {
    case LogLevel::kDebug:
      return "DEBUG";
    case LogLevel::kInfo:
      return "INFO";
    case LogLevel::kWarn:
      return "WARN";
    case LogLevel::kError:
      return "ERROR";
  }
  return "INFO";
}

// ISO-8601 UTC with milliseconds: frames arrive several times per second, seconds are too coarse.
std::string utc_timestamp() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(now);
  const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
  std::tm tm{};
  gmtime_r(&t, &tm);
  std::array<char, 32> buf{};
  const std::size_t len = std::strftime(buf.data(), buf.size(), "%Y-%m-%dT%H:%M:%S", &tm);
  std::string out(buf.data(), len);
  const auto millis = static_cast<int>(ms);  // 0..999, written as exactly three digits
  out += '.';
  out += static_cast<char>('0' + millis / 100);
  out += static_cast<char>('0' + (millis / 10) % 10);
  out += static_cast<char>('0' + millis % 10);
  out += 'Z';
  return out;
}

constexpr std::size_t kLevelWidth = 5;  // "ERROR"
constexpr std::size_t kComponentWidth =
    15;  // most class names fit; longer ones just push the column

constexpr Logger kLog{"Logging"};

void pad_to(std::string& out, std::size_t start, std::size_t width) {
  const std::size_t used = out.size() - start;
  if (used < width) {
    out.append(width - used, ' ');
  }
}

// key=value; values with spaces or separators are quoted so the line still splits cleanly.
void append_field(std::string& out, const std::string& key, const std::string& value) {
  out += key;
  out += '=';
  const bool quote = value.empty() || value.find_first_of(" |=\"") != std::string::npos;
  if (quote) {
    out += '"';
  }
  out += value;
  if (quote) {
    out += '"';
  }
}

std::string text_line(LogLevel level, std::string_view component, std::string_view message,
                      const LogFields& fields) {
  std::string out = utc_timestamp();
  out += " | ";
  std::size_t start = out.size();
  out += level_name(level);
  pad_to(out, start, kLevelWidth);
  out += " | ";
  out += kLogAppName;
  out += " | ";
  start = out.size();
  out += component;
  pad_to(out, start, kComponentWidth);
  out += " | ";
  out += message;
  if (!fields.empty()) {
    out += " |";
    for (const auto& [key, value] : fields) {
      out += ' ';
      append_field(out, key, value);
    }
  }
  return out;
}

std::string json_line(LogLevel level, std::string_view component, std::string_view message,
                      const LogFields& fields) {
  nlohmann::ordered_json j;
  j["time"] = utc_timestamp();
  j["level"] = level_name(level);
  j["app"] = std::string(kLogAppName);
  j["class"] = std::string(component);
  j["msg"] = std::string(message);
  for (const auto& [key, value] : fields) {
    j[key] = value;
  }
  return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

}  // namespace

void set_log_level(LogLevel level) { g_level.store(level); }
LogLevel log_level() { return g_level.load(); }
bool log_enabled(LogLevel level) { return level >= g_level.load(); }

std::optional<LogLevel> parse_log_level(std::string_view name) {
  std::string s(name);
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (s == "debug") {
    return LogLevel::kDebug;
  }
  if (s == "info") {
    return LogLevel::kInfo;
  }
  if (s == "warn" || s == "warning") {
    return LogLevel::kWarn;
  }
  if (s == "error") {
    return LogLevel::kError;
  }
  return std::nullopt;
}

void set_log_format(LogFormat format) { g_format.store(format); }
LogFormat log_format() { return g_format.load(); }

std::optional<LogFormat> parse_log_format(std::string_view name) {
  std::string s(name);
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (s == "text") {
    return LogFormat::kText;
  }
  if (s == "json") {
    return LogFormat::kJson;
  }
  return std::nullopt;
}

void init_logging(const EnvLookup& env) {
  // Format first, so a warning about the level is already written in the chosen format.
  if (const auto value = env("LOG_FORMAT"); value && !value->empty()) {
    if (const auto format = parse_log_format(*value)) {
      set_log_format(*format);
    } else {
      kLog.warn("unknown LOG_FORMAT '" + *value + "' (use text or json); keeping text");
    }
  }
  if (const auto value = env("LOG_LEVEL"); value && !value->empty()) {
    if (const auto level = parse_log_level(*value)) {
      set_log_level(*level);
    } else {
      kLog.warn("unknown LOG_LEVEL '" + *value +
                "' (use debug, info, warn or error); keeping info");
    }
  }
}

void set_log_sink(std::function<void(const std::string&)> sink) {
  const std::lock_guard<std::mutex> lock(g_mutex);
  g_sink = std::move(sink);
}

void log(LogLevel level, std::string_view component, std::string_view message,
         const LogFields& fields) noexcept {
  if (!log_enabled(level)) {
    return;
  }
  // Formatting allocates and a sink may throw; a failed log line must never end the program
  // (for example from a shutdown path), so it is dropped instead.
  try {
    const std::string line = log_format() == LogFormat::kJson
                                 ? json_line(level, component, message, fields)
                                 : text_line(level, component, message, fields);
    const std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sink) {
      g_sink(line);
      return;
    }
    std::cerr << line << '\n';
    std::cerr.flush();
  } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the line is dropped on purpose
  }
}

std::string redact_url(std::string_view url) {
  const std::size_t scheme = url.find("://");
  if (scheme == std::string_view::npos) {
    return std::string(url);
  }
  const std::size_t authority = scheme + 3;
  const std::size_t end = url.find_first_of("/?#", authority);
  const std::string_view host_part = url.substr(
      authority, end == std::string_view::npos ? std::string_view::npos : end - authority);
  const std::size_t at = host_part.rfind('@');
  if (at == std::string_view::npos) {
    return std::string(url);
  }
  std::string out(url.substr(0, authority));
  out += "***@";
  out += url.substr(authority + at + 1);
  return out;
}

}  // namespace sentinel::core
