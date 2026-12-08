#pragma once
// One camera: a thread that opens the source, runs frames through the motion gate and pushes the
// survivors into the shared frame queue; reconnects after errors until stopped.

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>
#include <string>
#include <thread>

#include "BoundedQueue.h"
#include "CameraDirectory.h"
#include "EdgeOptions.h"
#include "FramePreview.h"
#include "IFrameSource.h"
#include "MotionGate.h"

namespace sentinel::edge {

struct QueuedFrame {
  std::string camera_id;
  cv::Mat bgr;
  cv::Mat detail;  // the same picture in more detail for reading plates; empty = none
};
using FrameQueue = core::BoundedQueue<QueuedFrame>;

using SourceFactory = std::function<std::unique_ptr<ingest::IFrameSource>(
    const CameraConfig&, const ingest::SourceOptions&)>;

class CameraReader {
 public:
  // `options`, `open_source`, `queue`, `counters` and `preview` (may be null) must outlive the
  // reader.
  CameraReader(CameraConfig config, const EdgeOptions& options, const SourceFactory& open_source,
               FrameQueue& queue, EdgeCounters& counters, IFramePreview* preview = nullptr);
  ~CameraReader();

  CameraReader(const CameraReader&) = delete;
  CameraReader& operator=(const CameraReader&) = delete;
  CameraReader(CameraReader&&) = delete;
  CameraReader& operator=(CameraReader&&) = delete;

  void start();
  // Interrupts a blocked read or connection attempt, then joins the thread. Idempotent.
  void stop();

  [[nodiscard]] const CameraConfig& config() const noexcept { return config_; }

 private:
  void run();
  void stream_once(const ingest::SourceOptions& source_options);
  void forward(ingest::Frame frame, ingest::MotionGate& gate);
  void track_lag(double pts_seconds);
  void set_current(ingest::IFrameSource* source);
  void interruptible_sleep(std::chrono::milliseconds total) const;

  CameraConfig config_;
  const EdgeOptions& options_;
  const SourceFactory& open_source_;
  FrameQueue& queue_;
  EdgeCounters& counters_;
  IFramePreview* preview_;  // dashboard live view, may be null

  std::atomic<bool> stop_{false};
  std::mutex source_mutex_;
  ingest::IFrameSource* current_{nullptr};  // guarded by source_mutex_; lets stop() interrupt
  // Lag measurement, touched only by the reader thread.
  bool lag_started_{false};
  std::chrono::steady_clock::time_point lag_wall_origin_;
  double lag_pts_origin_{0.0};

  std::thread thread_;
};

}  // namespace sentinel::edge
