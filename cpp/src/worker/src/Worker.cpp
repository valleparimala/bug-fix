#include "Worker.h"

#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <optional>
#include <thread>
#include <utility>

#include "Base64.h"
#include "EventJson.h"
#include "Log.h"

namespace sentinel::worker {

constexpr core::Logger kLog{"Worker"};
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

void Worker::set_frame_budget(const core::AppConfig& config,
                              std::shared_ptr<pipeline::PipelineStats> stats) {
  budget_ = std::make_unique<pipeline::FrameBudget>(config);
  pipeline_stats_ = std::move(stats);
}

void Worker::handle(ITransport& transport, const Delivery& delivery) {
  ++stats_.messages;
  std::string camera_id = "unknown";  // known once the message parses; used to tag error logs
  try {
    const nlohmann::json msg = nlohmann::json::parse(delivery.body);
    camera_id = msg.at("camera_id").get<std::string>();
    const double timestamp = msg.value("timestamp", clock_());
    const std::string frame_b64 = msg.at("frame_data").get<std::string>();

    // Frame budget: drop before paying for base64 / JPEG decode. A processed frame is counted as
    // "frames_in" by the pipeline itself; only the frames dropped here are counted here, so `in`
    // = processed + dropped for the queue worker and = processed for the edge service.
    if (budget_) {
      if (const auto reason = budget_->drop_reason(camera_id, timestamp, clock_())) {
        pipeline_stats_->count("frames_in");
        pipeline_stats_->count(std::string("drop_") + pipeline::drop_reason_name(*reason));
        kLog.debug("frame dropped by the budget",
                   {{"camera", camera_id}, {"reason", pipeline::drop_reason_name(*reason)}});
        transport.ack(delivery.tag);
        return;
      }
    }

    cv::Mat frame;
    {
      std::optional<pipeline::PipelineStats::Timer> decode_timer;
      if (pipeline_stats_) {
        decode_timer.emplace(*pipeline_stats_, "decode");
      }
      const auto bytes = core::base64_decode(frame_b64);
      if (!bytes) {
        throw std::invalid_argument("frame_data is not valid base64");
      }
      frame = cv::imdecode(*bytes, cv::IMREAD_COLOR);
    }
    if (frame.empty()) {
      ++stats_.bad_messages;  // Python: img is None -> ack and skip
      kLog.warn("frame_data is not a decodable image, dropping the message",
                {{"camera", camera_id}, {"bytes", std::to_string(frame_b64.size())}});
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
      kLog.debug("event published", {{"camera", camera_id},
                                     {"event", event.event_id},
                                     {"detections", std::to_string(event.detections.size())}});
    }
  } catch (const TransportError&) {
    throw;  // not acked: redelivered after reconnect
  } catch (const nlohmann::json::exception& e) {
    ++stats_.bad_messages;
    kLog.warn(std::string("dropping malformed message: ") + e.what(),
              {{"camera", camera_id}, {"delivery_tag", std::to_string(delivery.tag)}});
  } catch (const std::invalid_argument& e) {
    ++stats_.bad_messages;
    kLog.warn(std::string("dropping malformed message: ") + e.what(),
              {{"camera", camera_id}, {"delivery_tag", std::to_string(delivery.tag)}});
  } catch (const std::exception& e) {
    ++stats_.processing_errors;
    kLog.error(std::string("error processing frame: ") + e.what(),
               {{"camera", camera_id}, {"delivery_tag", std::to_string(delivery.tag)}});
  }
  transport.ack(delivery.tag);
}

void Worker::run(const std::function<std::unique_ptr<ITransport>()>& connect,
                 const std::atomic<bool>& stop, std::chrono::milliseconds retry_delay) {
  while (!stop.load()) {
    try {
      kLog.info("connecting to the message broker");
      const std::unique_ptr<ITransport> transport = connect();
      kLog.info("inference worker running");
      while (!stop.load()) {
        if (const auto delivery = transport->next(std::chrono::milliseconds(500))) {
          handle(*transport, *delivery);
        }
      }
    } catch (const TransportError& e) {
      if (stop.load()) {
        break;
      }
      kLog.error(std::string("broker connection error, retrying: ") + e.what());
      interruptible_sleep(retry_delay, stop);
    }
  }
  kLog.info("worker stopped cleanly");
}

}  // namespace sentinel::worker
