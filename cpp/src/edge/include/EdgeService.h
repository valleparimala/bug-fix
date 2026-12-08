#pragma once
// The edge service - ingestion + inference in one process (architecture brief). It supervises:
//
//   CameraReader (one thread per camera):  source (libav, optional HW decode) -> motion gate
//                                          -> bounded drop-oldest queue
//   inference thread:                      queue -> IFrameAnalyzer -> EventPublisher -> sinks
//   supervisor (this class):               polls the camera directory, starts/stops readers, logs
//   stats
//
// Frames never touch a message broker, JPEG or base64 on the way to the AI; only the (rare)
// published events carry a JPEG of the triggering frame.

#include <atomic>
#include <functional>
#include <memory>
#include <string>

#include "CameraDirectory.h"
#include "CameraReader.h"
#include "EdgeOptions.h"
#include "IEventSink.h"
#include "IFrameAnalyzer.h"

namespace sentinel::edge {

class EdgeService {
 public:
  using SourceFactory = edge::SourceFactory;
  using WallClock = std::function<double()>;  // unix seconds, stamps published events

  // `directory`, `analyzer`, `sink` and `preview` (may be null) must outlive the service.
  EdgeService(EdgeOptions options, ICameraDirectory& directory, SourceFactory open_source,
              pipeline::IFrameAnalyzer& analyzer, IEventSink& sink,
              std::function<std::string()> event_ids, WallClock clock,
              IFramePreview* preview = nullptr);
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
