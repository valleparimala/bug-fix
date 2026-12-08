#include "EventPublisher.h"

#include <exception>
#include <opencv2/imgcodecs.hpp>
#include <string>
#include <utility>
#include <vector>

#include "Base64.h"
#include "Log.h"

namespace sentinel::edge {

constexpr core::Logger kLog{"EventPublisher"};

namespace {

// One line per delivered event: which vehicles it reported, each with its plate and how far the
// plate vote has got, e.g. vehicles="gate1_3c9e0a7b car MH12AB1234 locked; gate1_77d0e112 bus -
// none". A line that cannot be built (out of memory) is dropped: the event was delivered
// regardless.
void log_published(const events::DetectionEvent& event) noexcept {
  if (!core::log_enabled(core::LogLevel::kInfo)) {
    return;
  }
  try {
    std::string vehicles;
    for (const events::VehicleDetection& d : event.detections) {
      if (!vehicles.empty()) {
        vehicles += "; ";
      }
      vehicles += d.stable_vehicle_id + " " + d.class_name + " " + d.license_plate.value_or("-") +
                  " " + d.plate_status;
    }
    kLog.info("event published", {{"camera", event.camera_id},
                                  {"event", event.event_id},
                                  {"count", std::to_string(event.detections.size())},
                                  {"vehicles", vehicles}});
  } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the line is dropped on purpose
  }
}

}  // namespace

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
    log_published(event);
    return true;
  } catch (const std::exception& e) {
    kLog.error(std::string("event not delivered: ") + e.what(), {{"camera", camera_id}});
    return false;
  }
}

}  // namespace sentinel::edge
