#pragma once
// Logging. Every line carries the app name (SENTINELAI) and the class that wrote it, so a search
// such as `grep "| PlateReader"` or `grep SENTINELAI` finds what you need:
//
//   ...T17:42:25.402Z | INFO  | SENTINELAI | CameraReader    | camera connected | camera=cam1
//
// LOG_FORMAT=json writes one JSON object per line instead (for log tools; same shape as the Go
// services' slog JSON plus "app" and "class"). Extra context goes in `fields` ({"camera", "cam1"},
// {"track", "7"}) so a search can filter on it.
//
// Level: LOG_LEVEL=debug|info|warn|error (default info). `debug` adds per-frame detail
// (detections, tracking, OCR reads, skips) for live debugging; the hot path only builds those
// messages when `log_enabled(kDebug)`.
//
// Use: one `constexpr core::Logger kLog{"ClassName"};` per source file, then `kLog.info("...")`.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Config.h"

namespace sentinel::core {

enum class LogLevel : std::uint8_t { kDebug, kInfo, kWarn, kError };
enum class LogFormat : std::uint8_t { kText, kJson };

// The app name on every line.
inline constexpr std::string_view kLogAppName = "SENTINELAI";

using LogFields = std::vector<std::pair<std::string, std::string>>;

// Messages below the threshold are dropped. Thread-safe.
void set_log_level(LogLevel level);
[[nodiscard]] LogLevel log_level();
[[nodiscard]] bool log_enabled(LogLevel level);

void set_log_format(LogFormat format);
[[nodiscard]] LogFormat log_format();

// "debug" / "info" / "warn" / "warning" / "error", case-insensitive.
[[nodiscard]] std::optional<LogLevel> parse_log_level(std::string_view name);
// "text" / "json", case-insensitive.
[[nodiscard]] std::optional<LogFormat> parse_log_format(std::string_view name);

// Applies LOG_LEVEL and LOG_FORMAT from the environment; an unknown value is reported and the
// default kept.
void init_logging(const EnvLookup& env);

// Redirects output (tests); an empty function restores stderr.
void set_log_sink(std::function<void(const std::string& line)> sink);

// Writes one line for `component` (the class name). Never throws: a line that cannot be formatted
// or written is dropped, so logging is safe on shutdown paths and inside destructors.
void log(LogLevel level, std::string_view component, std::string_view message,
         const LogFields& fields = {}) noexcept;

// A class's logger: stamps every line with its class name. Cheap, constant-initialised, copyable.
class Logger {
 public:
  constexpr explicit Logger(std::string_view component) : component_(component) {}

  void debug(std::string_view m, const LogFields& f = {}) const noexcept {
    log(LogLevel::kDebug, component_, m, f);
  }
  void info(std::string_view m, const LogFields& f = {}) const noexcept {
    log(LogLevel::kInfo, component_, m, f);
  }
  void warn(std::string_view m, const LogFields& f = {}) const noexcept {
    log(LogLevel::kWarn, component_, m, f);
  }
  void error(std::string_view m, const LogFields& f = {}) const noexcept {
    log(LogLevel::kError, component_, m, f);
  }

  [[nodiscard]] constexpr std::string_view component() const { return component_; }

 private:
  std::string_view component_;  // points at a string literal
};

// `rtsp://user:secret@host/path` -> `rtsp://***@host/path`: camera URLs carry credentials and must
// never reach the logs.
[[nodiscard]] std::string redact_url(std::string_view url);

}  // namespace sentinel::core
