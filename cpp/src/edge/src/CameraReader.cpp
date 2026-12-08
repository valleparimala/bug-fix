#include "CameraReader.h"

#include <optional>
#include <utility>

#include "Log.h"
#include "MotionGate.h"

namespace sentinel::edge {

constexpr core::Logger kLog{"CameraReader"};

namespace {
constexpr std::chrono::milliseconds kSleepSlice{50};  // how often a sleeping reader checks stop()
}  // namespace

CameraReader::CameraReader(CameraConfig config, const EdgeOptions& options,
                           const SourceFactory& open_source, FrameQueue& queue,
                           EdgeCounters& counters, IFramePreview* preview)
    : config_(std::move(config)),
      options_(options),
      open_source_(open_source),
      queue_(queue),
      counters_(counters),
      preview_(preview) {}

CameraReader::~CameraReader() { stop(); }

void CameraReader::start() {
  thread_ = std::thread([this] { run(); });
  kLog.info("camera started", {{"camera", config_.id}, {"source", core::redact_url(config_.url)}});
}

void CameraReader::stop() {
  stop_.store(true);
  {
    const std::lock_guard<std::mutex> lock(source_mutex_);
    if (current_ != nullptr) {
      current_->interrupt();
    }
  }
  if (thread_.joinable()) {
    thread_.join();
  }
}

void CameraReader::set_current(ingest::IFrameSource* source) {
  const std::lock_guard<std::mutex> lock(source_mutex_);
  current_ = source;
}

void CameraReader::interruptible_sleep(std::chrono::milliseconds total) const {
  for (auto waited = std::chrono::milliseconds(0); waited < total && !stop_.load();
       waited += kSleepSlice) {
    std::this_thread::sleep_for(kSleepSlice);
  }
}

// One connection: open the source, then forward its frames until it ends, fails or stop() is
// called.
void CameraReader::stream_once(const ingest::SourceOptions& source_options) {
  const std::unique_ptr<ingest::IFrameSource> source = open_source_(config_, source_options);
  set_current(source.get());
  // Cleared on every way out of this scope (before `source` is destroyed), so stop() never
  // interrupts a source that no longer exists.
  struct ClearCurrent {
    CameraReader& owner;
    ClearCurrent(const ClearCurrent&) = delete;
    ClearCurrent& operator=(const ClearCurrent&) = delete;
    ClearCurrent(ClearCurrent&&) = delete;
    ClearCurrent& operator=(ClearCurrent&&) = delete;
    ~ClearCurrent() { owner.set_current(nullptr); }
  };
  const ClearCurrent clear_current{*this};
  kLog.info(
      "camera connected",
      {{"camera", config_.id}, {"decode", source->hardware_decoding() ? "hardware" : "software"}});
  lag_started_ = false;  // a new connection starts a new measurement
  ingest::MotionGate gate(options_.motion);
  while (!stop_.load()) {
    std::optional<ingest::Frame> frame = source->next();
    if (!frame) {
      return;  // end of stream, or interrupted
    }
    forward(std::move(*frame), gate);
  }
}

// Measures how far this camera is behind real time: wall time elapsed since the connection minus
// stream time elapsed. Near 0 = live; a growing value means frames are being read slower than they
// are produced.
void CameraReader::track_lag(double pts_seconds) {
  const auto now = std::chrono::steady_clock::now();
  if (!lag_started_) {
    lag_started_ = true;
    lag_wall_origin_ = now;
    lag_pts_origin_ = pts_seconds;
  }
  const double wall = std::chrono::duration<double>(now - lag_wall_origin_).count();
  const double stream = pts_seconds - lag_pts_origin_;
  counters_.stream_lag_ms.store(static_cast<std::int64_t>((wall - stream) * 1000.0));
}

// Shows the frame to the live preview, then (for AI frames only) counts it, drops it when nothing
// moved, otherwise queues it for inference.
void CameraReader::forward(ingest::Frame frame, ingest::MotionGate& gate) {
  track_lag(frame.pts_seconds);
  if (preview_ != nullptr) {
    preview_->offer(config_.id,
                    frame.bgr);  // the dashboard sees the scene even when the gate is closed
  }
  if (!frame.analyze) {
    return;  // a live-view-only frame: the AI does not need it
  }
  ++counters_.frames_read;
  if (options_.motion_gate && !gate.update(frame.bgr, frame.pts_seconds).pass) {
    ++counters_.frames_gated;
    return;
  }
  ++counters_.frames_queued;
  if (queue_.push({config_.id, std::move(frame.bgr), std::move(frame.detail)})) {
    ++counters_.frames_dropped;
  }
}

void CameraReader::run() {
  ingest::SourceOptions source_options = options_.source;
  source_options.cancel = &stop_;  // also aborts a connection attempt in progress
  source_options.preview_fps = preview_ != nullptr ? options_.preview_fps : 0.0;
  const core::LogFields who = {{"camera", config_.id}};
  while (!stop_.load()) {
    try {
      stream_once(source_options);
      if (!stop_.load() && options_.files_once) {
        // Offline runs (plate regression checks): every frame of the file once, then nothing.
        kLog.info("camera finished: end of the video file", who);
        break;
      }
      if (!stop_.load()) {
        kLog.warn("stream ended, reconnecting", who);
        interruptible_sleep(options_.reconnect_delay);
      }
    } catch (const ingest::SourceError& e) {
      if (stop_.load()) {
        break;
      }
      ++counters_.source_errors;
      kLog.error(std::string("camera source error, retrying: ") + e.what(), who);
      interruptible_sleep(options_.reconnect_delay);
    } catch (const std::exception& e) {
      if (stop_.load()) {
        break;
      }
      ++counters_.source_errors;
      kLog.error(std::string("unexpected camera error: ") + e.what(), who);
      interruptible_sleep(options_.reconnect_delay);
    }
  }
  kLog.info("camera thread stopped", who);
}

}  // namespace sentinel::edge
