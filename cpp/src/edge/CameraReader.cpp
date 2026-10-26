#include "edge/CameraReader.hpp"

#include <optional>
#include <utility>

#include "core/Log.hpp"
#include "ingest/MotionGate.hpp"

namespace sentinel::edge {

using namespace std::chrono_literals;

CameraReader::CameraReader(CameraConfig config, const EdgeOptions& options,
                           const SourceFactory& open_source, FrameQueue& queue,
                           EdgeCounters& counters)
    : config_(std::move(config)),
      options_(options),
      open_source_(open_source),
      queue_(queue),
      counters_(counters) {}

CameraReader::~CameraReader() { stop(); }

void CameraReader::start() {
  thread_ = std::thread([this] { run(); });
  core::log_info("camera started",
                 {{"camera", config_.id}, {"source", core::redact_url(config_.url)}});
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
  for (auto waited = 0ms; waited < total && !stop_.load(); waited += 50ms) {
    std::this_thread::sleep_for(50ms);
  }
}

void CameraReader::run() {
  ingest::SourceOptions source_options = options_.source;
  source_options.cancel = &stop_;  // also aborts a connection attempt in progress
  const core::LogFields who = {{"camera", config_.id}};
  while (!stop_.load()) {
    try {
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
      core::log_info("camera connected",
                     {{"camera", config_.id},
                      {"decode", source->hardware_decoding() ? "hardware" : "software"}});
      ingest::MotionGate gate(options_.motion);
      while (!stop_.load()) {
        std::optional<ingest::Frame> frame = source->next();
        if (!frame) {
          break;  // end of stream, or interrupted
        }
        ++counters_.frames_read;
        if (options_.motion_gate && !gate.update(frame->bgr, frame->pts_seconds).pass) {
          ++counters_.frames_gated;
          continue;
        }
        ++counters_.frames_queued;
        if (queue_.push({config_.id, std::move(frame->bgr)})) {
          ++counters_.frames_dropped;
        }
      }
      if (!stop_.load()) {
        core::log_warn("stream ended, reconnecting", who);
        interruptible_sleep(options_.reconnect_delay);
      }
    } catch (const ingest::SourceError& e) {
      if (stop_.load()) {
        break;
      }
      ++counters_.source_errors;
      core::log_error(std::string("camera source error, retrying: ") + e.what(), who);
      interruptible_sleep(options_.reconnect_delay);
    } catch (const std::exception& e) {
      if (stop_.load()) {
        break;
      }
      ++counters_.source_errors;
      core::log_error(std::string("unexpected camera error: ") + e.what(), who);
      interruptible_sleep(options_.reconnect_delay);
    }
  }
}

}  // namespace sentinel::edge
