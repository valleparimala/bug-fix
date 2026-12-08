#pragma once
// Turns a frame result into a detection event (with a JPEG of the triggering frame) and hands it
// to the event sink. One job: build + deliver, never throw.

#include <functional>
#include <opencv2/core.hpp>
#include <string>

#include "IEventSink.h"
#include "IFrameAnalyzer.h"

namespace sentinel::edge {

class EventPublisher {
 public:
  using IdGenerator = std::function<std::string()>;
  using WallClock = std::function<double()>;  // unix seconds

  // `sink` must outlive the publisher.
  EventPublisher(IEventSink& sink, IdGenerator event_ids, WallClock clock, int jpeg_quality);

  // True when the sink accepted the event; false (and a logged error) when delivery failed.
  [[nodiscard]] bool publish(const std::string& camera_id, const cv::Mat& frame,
                             const pipeline::FrameResult& result);

 private:
  IEventSink& sink_;
  IdGenerator event_ids_;
  WallClock clock_;
  int jpeg_quality_;
};

}  // namespace sentinel::edge
