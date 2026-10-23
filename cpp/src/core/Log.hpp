#pragma once
// Structured logging: one JSON object per line on stderr (same shape as the Go services' slog JSON
// output so one log pipeline can read both). Extra context goes in `fields`
// ({"camera", "cam1"}, {"track", "7"}) so a log search can filter on it.
//
// Level: LOG_LEVEL=debug|info|warn|error (default info). `debug` adds per-frame detail
// (detections, tracking, OCR reads, skips) for live debugging; the hot path only builds those
// messages when `log_enabled(kDebug)`.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/Config.hpp"

namespace sentinel::core {

enum class LogLevel : std::uint8_t { kDebug, kInfo, kWarn, kError };

using LogFields = std::vector<std::pair<std::string, std::string>>;

// Messages below the threshold are dropped. Thread-safe.
void set_log_level(LogLevel level);
[[nodiscard]] LogLevel log_level();
[[nodiscard]] bool log_enabled(LogLevel level);

// "debug" / "info" / "warn" / "warning" / "error", case-insensitive.
[[nodiscard]] std::optional<LogLevel> parse_log_level(std::string_view name);

// Applies LOG_LEVEL from the environment; an unknown value is reported and info is kept.
void init_logging(const EnvLookup& env);

// Redirects output (tests); an empty function restores stderr.
void set_log_sink(std::function<void(const std::string& line)> sink);

void log(LogLevel level, std::string_view message, const LogFields& fields = {});

inline void log_debug(std::string_view m, const LogFields& f = {}) { log(LogLevel::kDebug, m, f); }
inline void log_info(std::string_view m, const LogFields& f = {}) { log(LogLevel::kInfo, m, f); }
inline void log_warn(std::string_view m, const LogFields& f = {}) { log(LogLevel::kWarn, m, f); }
inline void log_error(std::string_view m, const LogFields& f = {}) { log(LogLevel::kError, m, f); }

// `rtsp://user:secret@host/path` -> `rtsp://***@host/path`: camera URLs carry credentials and must
// never reach the logs.
[[nodiscard]] std::string redact_url(std::string_view url);

}  // namespace sentinel::core
