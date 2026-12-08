#include "sinks/CompositeSink.h"

#include <exception>
#include <stdexcept>
#include <string>
#include <utility>

namespace sentinel::edge {

CompositeSink::CompositeSink(std::vector<std::unique_ptr<IEventSink>> sinks)
    : sinks_(std::move(sinks)) {}

void CompositeSink::publish(const events::DetectionEvent& event) {
  std::string failures;
  for (const auto& sink : sinks_) {
    try {
      sink->publish(event);
    } catch (const std::exception& e) {
      failures += std::string(failures.empty() ? "" : "; ") + e.what();
    }
  }
  if (!failures.empty()) {
    throw std::runtime_error(failures);
  }
}

}  // namespace sentinel::edge
