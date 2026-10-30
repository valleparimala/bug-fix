#include "EventPublisher.h"

#include <exception>
#include <opencv2/imgcodecs.hpp>
#include <utility>
#include <vector>

#include "Base64.h"
#include "Log.h"

namespace sentinel::edge {

constexpr core::Logger kLog{"EventPublisher"};

EventPublisher::EventPublisher(IEventSink& sink, IdGenerator event_ids, WallClock clock,
                               int jpeg_quality)
    : sink_(sink),
      event_ids_(std::move(event_ids)),
      clock_(std::move(clock)),
      jpeg_quality_(jpeg_quality) {}

bool EventPublisher::publish(const std::string& camera_id, const cv::Mat& frame,
                             const pipeline::FrameResult& result) {
  std::vector<unsigned char> jpeg;
  cv::imencode(".jpg", frame, jpeg, {cv::IMWRITE_JPEG_QUALITY, jpeg_quality_});

  events::DetectionEvent event;
  event.event_id = event_ids_();
  event.camera_id = camera_id;
  event.timestamp = clock_();
  // Only vehicles that have matured (or found a plate) are reported: a young track that happens to
  // share a frame with a publishing vehicle is usually a one-frame flicker, not a new vehicle.
  for (const events::VehicleDetection& d : result.detections) {
    if (d.mature) {
      event.detections.push_back(d);
    }
  }
  event.situations = result.situations;
  event.frame_data = core::base64_encode(jpeg);
  try {
    sink_.publish(event);
    return true;
  } catch (const std::exception& e) {
    kLog.error(std::string("event not delivered: ") + e.what(), {{"camera", camera_id}});
    return false;
  }
}

}  // namespace sentinel::edge
