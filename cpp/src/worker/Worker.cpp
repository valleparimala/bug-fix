#include "worker/Worker.hpp"

#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <thread>
#include <utility>

#include "core/Base64.hpp"
#include "core/Log.hpp"
#include "events/EventJson.hpp"

namespace sentinel::worker {
namespace {

// Sleeps up to `total`, waking early when `stop` is set (shutdown must not wait 5 s).
void interruptible_sleep(std::chrono::milliseconds total, const std::atomic<bool>& stop) {
  constexpr std::chrono::milliseconds kSlice(100);
  for (auto waited = std::chrono::milliseconds(0); waited < total && !stop.load();
       waited += kSlice) {
    std::this_thread::sleep_for(kSlice);
  }
}

}  // namespace

Worker::Worker(FrameHandler handler, std::string publish_routing_key, EventIdGenerator event_ids,
               Clock clock)
    : handler_(std::move(handler)),
      publish_key_(std::move(publish_routing_key)),
      event_ids_(std::move(event_ids)),
      clock_(std::move(clock)) {}

void Worker::handle(ITransport& transport, const Delivery& delivery) {
  ++stats_.messages;
  try {
    const nlohmann::json msg = nlohmann::json::parse(delivery.body);
    const std::string camera_id = msg.at("camera_id").get<std::string>();
    const double timestamp = msg.value("timestamp", clock_());
    const std::string frame_b64 = msg.at("frame_data").get<std::string>();

    const auto bytes = core::base64_decode(frame_b64);
    if (!bytes) throw std::invalid_argument("frame_data is not valid base64");
    const cv::Mat frame = cv::imdecode(*bytes, cv::IMREAD_COLOR);
    if (frame.empty()) {
      ++stats_.bad_messages;  // Python: img is None -> ack and skip
      transport.ack(delivery.tag);
      return;
    }

    const pipeline::FrameResult result = handler_(camera_id, frame);
    if (result.publish) {
      events::DetectionEvent event;
      event.event_id = event_ids_();
      event.camera_id = camera_id;
      event.timestamp = timestamp;
      event.detections = result.detections;
      event.situations = result.situations;
      event.frame_data = frame_b64;
      transport.publish(publish_key_, events::to_json(event));
      ++stats_.events_published;
    }
  } catch (const TransportError&) {
    throw;  // not acked: redelivered after reconnect
  } catch (const nlohmann::json::exception& e) {
    ++stats_.bad_messages;
    core::log_warn(std::string("dropping malformed message: ") + e.what());
  } catch (const std::invalid_argument& e) {
    ++stats_.bad_messages;
    core::log_warn(std::string("dropping malformed message: ") + e.what());
  } catch (const std::exception& e) {
    ++stats_.processing_errors;
    core::log_error(std::string("error processing frame: ") + e.what());
  }
  transport.ack(delivery.tag);
}

void Worker::run(const std::function<std::unique_ptr<ITransport>()>& connect,
                 const std::atomic<bool>& stop, std::chrono::milliseconds retry_delay) {
  while (!stop.load()) {
    try {
      core::log_info("connecting to the message broker");
      const std::unique_ptr<ITransport> transport = connect();
      core::log_info("inference worker running");
      while (!stop.load()) {
        if (const auto delivery = transport->next(std::chrono::milliseconds(500))) {
          handle(*transport, *delivery);
        }
      }
    } catch (const TransportError& e) {
      if (stop.load()) break;
      core::log_error(std::string("broker connection error, retrying: ") + e.what());
      interruptible_sleep(retry_delay, stop);
    }
  }
  core::log_info("worker stopped cleanly");
}

}  // namespace sentinel::worker
