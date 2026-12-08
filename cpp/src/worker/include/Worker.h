#pragma once
// Phase 5b: message handling and the consume loop. Ports `callback` (the message part) and
// `start_worker` (reconnect + graceful shutdown) from demo_paddle.py.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <opencv2/core.hpp>
#include <string>

#include "AlprPipeline.h"
#include "Config.h"
#include "FrameBudget.h"
#include "ITransport.h"
#include "PipelineStats.h"

namespace sentinel::worker {

struct WorkerStats {
  std::uint64_t messages{0};
  std::uint64_t events_published{0};
  std::uint64_t bad_messages{0};       // unparsable JSON / base64 / image: acked and dropped
  std::uint64_t processing_errors{0};  // pipeline threw: acked and dropped, like the Python worker
};

class Worker {
 public:
  using FrameHandler =
      std::function<pipeline::FrameResult(const std::string& camera_id, const cv::Mat&)>;
  using Clock = std::function<double()>;  // unix seconds, default timestamp of a message
  using EventIdGenerator = std::function<std::string()>;

  Worker(FrameHandler handler, std::string publish_routing_key, EventIdGenerator event_ids,
         Clock clock);

  // Handles one delivery completely: decode, process, publish when the pipeline says so, ack.
  // Bad input and pipeline errors are logged and acked (poison messages must not loop forever);
  // a TransportError propagates WITHOUT ack so the broker redelivers after reconnect.
  void handle(ITransport& transport, const Delivery& delivery);

  // Consume loop with reconnect (`retry_delay` between attempts) until `stop` becomes true.
  // `connect` creates a fresh transport; it may throw TransportError.
  void run(const std::function<std::unique_ptr<ITransport>()>& connect,
           const std::atomic<bool>& stop,
           std::chrono::milliseconds retry_delay = std::chrono::seconds(5));

  [[nodiscard]] const WorkerStats& stats() const noexcept { return stats_; }

  // Drops frames before decoding according to MAX_FRAME_LAG_SEC / DETECT_EVERY_N_FRAMES /
  // TARGET_FPS and records the decode time + counters in `stats` (shared with the pipeline).
  void set_frame_budget(const core::AppConfig& config,
                        std::shared_ptr<pipeline::PipelineStats> stats);

 private:
  FrameHandler handler_;
  std::string publish_key_;
  EventIdGenerator event_ids_;
  Clock clock_;
  WorkerStats stats_;
  std::shared_ptr<pipeline::PipelineStats> pipeline_stats_;
  std::unique_ptr<pipeline::FrameBudget> budget_;
};

}  // namespace sentinel::worker
