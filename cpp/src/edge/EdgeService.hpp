#pragma once
// Phase 6: the edge service - ingestion + inference in one process (architecture brief):
//
//   per camera thread:  source (libav, optional HW decode) -> motion gate -> bounded queue
//   one inference thread: queue -> AlprPipeline -> event -> sinks (RabbitMQ / MQTT)
//   supervisor:         polls the camera directory, starts/stops camera threads, logs stats
//
// Frames never touch a message broker, JPEG or base64 on the way to the AI; only the (rare)
// published events carry a JPEG of the triggering frame.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "edge/CameraDirectory.hpp"
#include "edge/EventSink.hpp"
#include "ingest/FrameSource.hpp"
#include "ingest/MotionGate.hpp"
#include "pipeline/AlprPipeline.hpp"

namespace sentinel::edge {

struct EdgeOptions {
  std::size_t queue_capacity{8};  // frames waiting for inference, across all cameras (drop-oldest)
  bool motion_gate{true};
  ingest::MotionGateParams motion;
  ingest::SourceOptions source;
  std::chrono::milliseconds directory_poll{5000};
  std::chrono::milliseconds reconnect_delay{5000};
  std::chrono::milliseconds stats_interval{30000};
  int jpeg_quality{85};  // of the frame attached to published events
};

// Monotonic counters (a consistent-enough snapshot; each value is read atomically).
struct EdgeStats {
  std::uint64_t frames_read{0};     // delivered by sources
  std::uint64_t frames_gated{0};    // dropped by the motion gate (nothing moved)
  std::uint64_t frames_queued{0};   // handed to inference
  std::uint64_t frames_dropped{0};  // evicted from a full queue (inference too slow)
  std::uint64_t frames_inferred{0};
  std::uint64_t events_published{0};
  std::uint64_t event_failures{0};
  std::uint64_t source_errors{0};
  std::uint64_t inference_errors{0};
  std::size_t cameras_running{0};
};

class EdgeService {
 public:
  using SourceFactory = std::function<std::unique_ptr<ingest::IFrameSource>(
      const CameraConfig&, const ingest::SourceOptions&)>;
  using WallClock = std::function<double()>;  // unix seconds, stamps published events

  // `directory`, `pipeline` and `sink` must outlive the service.
  EdgeService(EdgeOptions options, ICameraDirectory& directory, SourceFactory open_source,
              pipeline::AlprPipeline& pipeline, IEventSink& sink,
              std::function<std::string()> event_ids, WallClock clock);
  ~EdgeService();

  EdgeService(const EdgeService&) = delete;
  EdgeService& operator=(const EdgeService&) = delete;
  EdgeService(EdgeService&&) = delete;
  EdgeService& operator=(EdgeService&&) = delete;

  // Blocks until `stop` is set, then stops every thread and returns.
  void run(const std::atomic<bool>& stop);

  [[nodiscard]] EdgeStats stats() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace sentinel::edge
