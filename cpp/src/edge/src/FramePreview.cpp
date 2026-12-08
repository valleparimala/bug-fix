#include "FramePreview.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <optional>
#include <utility>
#include <vector>

#include "AmqpTransport.h"
#include "Base64.h"
#include "Log.h"

namespace sentinel::edge {

constexpr core::Logger kLog{"FramePreview"};
namespace {

constexpr std::chrono::milliseconds kPollSlice{200};  // how often the worker checks for shutdown
constexpr double kEarlyTolerance = 0.15;  // share of an interval a frame may arrive early
constexpr double kReportSeconds = 30.0;   // how often the live-view statistics are logged

}  // namespace

FramePreview::FramePreview(PublisherFactory connect, const PreviewOptions& options, Clock now)
    : connect_(std::move(connect)),
      options_(options),
      interval_(1.0 / options.fps),
      now_(std::move(now)),
      queue_(options.queue_capacity) {
  thread_ = std::thread([this] { run(); });
}

FramePreview::~FramePreview() {
  // Pending pictures are dropped, not sent: they are stale, and sending them to an unreachable
  // broker blocked shutdown for over a minute (docker kills the process after 10 s).
  stopping_.store(true);
  queue_.close();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void FramePreview::offer(const std::string& camera_id, const cv::Mat& bgr) {
  if (bgr.empty()) {
    return;
  }
  const double now = now_();
  long long seq = 0;
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    CameraState& state = cameras_[camera_id];
    // The source already paces the frames; a small tolerance stops timer jitter from rejecting a
    // frame that is a few milliseconds early and so halving the rate.
    if (now + kEarlyTolerance * interval_ < state.next_due) {
      return;  // not due: the common case, costs one map lookup
    }
    // Nobody is watching this camera: no copy, no JPEG, no publish, except one test picture now
    // and then, which resumes the full rate once a viewer is there.
    if (!state.watched && options_.idle_probe_seconds > 0.0) {
      if (now < state.next_probe) {
        return;
      }
      state.next_probe = now + options_.idle_probe_seconds;
    }
    state.next_due = std::max(state.next_due + interval_, now + 0.5 * interval_);
    seq = state.seq++;
  }
  cv::Mat picture;  // a private, already shrunken copy: the camera keeps writing into its buffer
  if (options_.width > 0 && bgr.cols > options_.width) {
    const int height = std::max(1, bgr.rows * options_.width / bgr.cols);
    cv::resize(bgr, picture, cv::Size(options_.width, height), 0, 0, cv::INTER_AREA);
  } else {
    picture = bgr.clone();
  }
  queue_.push({camera_id, std::move(picture), now, seq});
}

void FramePreview::run() {
  kLog.info("live-view thread started");
  while (!stopping_.load()) {
    std::optional<PreviewFrame> item = queue_.pop(kPollSlice);
    if (!item) {
      if (queue_.finished()) {
        break;
      }
      continue;
    }
    try {
      const bool watched = send(*item);
      note_watched(item->camera_id, watched);
      if (watched) {
        note_sent(item->timestamp);
      }
    } catch (const std::exception& e) {
      kLog.warn(std::string("preview frame not sent: ") + e.what(), {{"camera", item->camera_id}});
    }
  }
  kLog.info("live-view thread stopped");
}

// Counts a delivered picture and, every kReportSeconds, logs the live-view rate and how long
// pictures took from the camera thread to the broker (queue wait + JPEG + confirm).
void FramePreview::note_sent(double offered_at) {
  const double now = now_();
  if (report_start_ < 0.0) {
    report_start_ = now;
  }
  const double age_ms = (now - offered_at) * 1000.0;
  ++sent_;
  age_sum_ms_ += age_ms;
  age_max_ms_ = std::max(age_max_ms_, age_ms);
  if (now - report_start_ >= kReportSeconds) {
    kLog.info("preview: sent=" + std::to_string(sent_) +
              " fps=" + std::to_string(static_cast<double>(sent_) / (now - report_start_)) +
              " avg_age_ms=" + std::to_string(age_sum_ms_ / static_cast<double>(sent_)) +
              " max_age_ms=" + std::to_string(age_max_ms_) +
              " dropped=" + std::to_string(queue_.dropped()));
    report_start_ = now;
    sent_ = 0;
    age_sum_ms_ = 0.0;
    age_max_ms_ = 0.0;
  }
}

// A camera's pictures reach a viewer (the API's live stream binds a queue per viewer) or not. The
// change is logged once each way; while unwatched, offer() lets through a test picture every
// idle_probe_seconds only.
void FramePreview::note_watched(const std::string& camera_id, bool watched) {
  if (options_.idle_probe_seconds <= 0.0) {
    return;  // pausing is off: every camera is sent, so there is nothing to pause or report
  }
  bool changed = false;
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    CameraState& state = cameras_[camera_id];
    changed = state.watched != watched;
    state.watched = watched;
    if (!watched && changed) {
      state.next_probe = now_() + options_.idle_probe_seconds;
    }
  }
  if (!changed) {
    return;
  }
  if (watched) {
    kLog.info("live view resumed: a viewer is watching", {{"camera", camera_id}});
  } else {
    kLog.info("live view paused: nobody is watching", {{"camera", camera_id}});
  }
}

bool FramePreview::send(const PreviewFrame& frame) {
  std::vector<unsigned char> jpeg;
  cv::imencode(".jpg", frame.bgr, jpeg, {cv::IMWRITE_JPEG_QUALITY, options_.jpeg_quality});

  nlohmann::ordered_json j;
  j["camera_id"] = frame.camera_id;
  j["timestamp"] = frame.timestamp;
  j["frame_data"] = core::base64_encode(jpeg);
  j["width"] = frame.bgr.cols;
  j["height"] = frame.bgr.rows;
  j["frame_seq"] = frame.seq;
  const std::string body = j.dump();
  const std::string key = "frames.full." + frame.camera_id;

  // One reconnect per frame: a broker restart costs at most a few pictures, never a stall. The
  // second failure is rethrown, so the loop always ends in a return or a throw.
  for (int attempt = 0;; ++attempt) {
    try {
      if (!publisher_) {
        publisher_ = connect_();
      }
      return publisher_->publish_if_routed(key, body);
    } catch (const worker::TransportError& e) {
      publisher_.reset();
      if (attempt == 1 || stopping_.load()) {  // no reconnect attempt while shutting down
        throw;
      }
      kLog.warn(std::string("preview: broker connection lost, reconnecting: ") + e.what());
    }
  }
}

std::unique_ptr<IFramePreview> make_preview(FramePreview::PublisherFactory connect,
                                            const PreviewOptions& options,
                                            FramePreview::Clock now) {
  if (options.fps <= 0.0) {
    return nullptr;
  }
  return std::make_unique<FramePreview>(std::move(connect), options, std::move(now));
}

std::unique_ptr<IFramePreview> make_amqp_preview(const std::string& url,
                                                 const std::string& exchange,
                                                 const PreviewOptions& options) {
  worker::AmqpConfig config;
  config.url = url;
  config.exchange = exchange;
  config.consume = false;  // publish-only connection
  // Short: a live-view picture is worthless after a few seconds, and a long wait for a dead broker
  // only delays shutdown.
  config.connect_timeout = std::chrono::milliseconds(3000);
  return make_preview(
      [config] { return std::unique_ptr<worker::IMessagePublisher>(worker::connect_amqp(config)); },
      options,
      [] {
        return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch())
            .count();
      });
}

}  // namespace sentinel::edge
