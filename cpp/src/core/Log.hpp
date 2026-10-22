#pragma once
// Phase 5: minimal structured logging, one JSON object per line on stderr (same shape as the Go
// services' slog JSON output so one log pipeline can read both).

#include <cstdint>
#include <string_view>

namespace sentinel::core {

enum class LogLevel : std::uint8_t { kDebug, kInfo, kWarn, kError };

// Messages below the threshold are dropped. Thread-safe.
void set_log_level(LogLevel level);
void log(LogLevel level, std::string_view message);

inline void log_info(std::string_view m) { log(LogLevel::kInfo, m); }
inline void log_warn(std::string_view m) { log(LogLevel::kWarn, m); }
inline void log_error(std::string_view m) { log(LogLevel::kError, m); }

}  // namespace sentinel::core
