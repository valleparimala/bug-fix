#pragma once
// Captures log lines as JSON objects for the duration of a test and restores the level, format and
// output afterwards. Shared by the tests that check what a component writes to the log.

#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "Log.h"

namespace sentinel::testing {

class LogCapture {
 public:
  LogCapture() : previous_(core::log_level()), previous_format_(core::log_format()) {
    core::set_log_format(core::LogFormat::kJson);  // tests read the fields back as JSON
    core::set_log_sink(
        [this](const std::string& line) { lines.push_back(nlohmann::json::parse(line)); });
  }
  ~LogCapture() {
    core::set_log_sink({});
    core::set_log_level(previous_);
    core::set_log_format(previous_format_);
  }
  LogCapture(const LogCapture&) = delete;
  LogCapture& operator=(const LogCapture&) = delete;
  LogCapture(LogCapture&&) = delete;
  LogCapture& operator=(LogCapture&&) = delete;

  // Every captured line whose message is `msg`, in order.
  [[nodiscard]] std::vector<nlohmann::json> with_msg(std::string_view msg) const {
    std::vector<nlohmann::json> out;
    for (const auto& line : lines) {
      if (line.value("msg", std::string()) == msg) {
        out.push_back(line);
      }
    }
    return out;
  }

  std::vector<nlohmann::json> lines;

 private:
  core::LogLevel previous_;
  core::LogFormat previous_format_;
};

}  // namespace sentinel::testing
