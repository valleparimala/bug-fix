#pragma once
// Fans an event out to several sinks; one failing sink does not stop the others.

#include <memory>
#include <vector>

#include "IEventSink.h"

namespace sentinel::edge {

class CompositeSink final : public IEventSink {
 public:
  explicit CompositeSink(std::vector<std::unique_ptr<IEventSink>> sinks);

  // Throws std::runtime_error listing every sink that failed (after trying them all).
  void publish(const events::DetectionEvent& event) override;

 private:
  std::vector<std::unique_ptr<IEventSink>> sinks_;
};

}  // namespace sentinel::edge
