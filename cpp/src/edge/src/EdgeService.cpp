#include "EdgeService.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <thread>
#include <utility>

#include "CameraSelection.h"
#include "EventPublisher.h"
#include "Log.h"

namespace sentinel::edge {

constexpr core::Logger kLog{"EdgeService"};

// Supervisor + inference loop. Reading cameras is CameraReader's job, building events
// EventPublisher's.
struct EdgeService::Impl {
  Impl(EdgeOptions o, ICameraDirectory& d, SourceFactory f, pipeline::IFrameAnalyzer& a,
       IEventSink& s, std::function<std::string()> ids, WallClock c, IFramePreview* p)
      : options(std::move(o)),
        directory(d),
        open_source(std::move(f)),
        analyzer(a),
        publisher(s, std::move(ids), std::move(c), options.jpeg_quality),
        queue(options.queue_capacity),
        preview(p) {}

  // --- inference thread ----------------------------------------------------------------------
  void infer_loop() {
    kLog.info("inference thread started");
    while (true) {
      // Shutting down: frames still queued are dropped, not analysed. They are stale live video,
      // and publishing their events could block on an unreachable broker past docker's stop
      // timeout.
      if (inference_stop.load()) {
        kLog.info("inference thread stopped",
                  {{"frames_analysed", std::to_string(counters.frames_inferred.load())},
                   {"frames_left_in_queue", std::to_string(queue.size())}});
        return;
      }
      std::optional<QueuedFrame> item = queue.pop(std::chrono::milliseconds(200));
      if (!item) {
        continue;
      }
      try {
        const pipeline::FrameResult result =
            analyzer.process(item->camera_id, item->bgr, item->detail);
        ++counters.frames_inferred;
        if (result.publish) {
          if (publisher.publish(item->camera_id, item->bgr, result)) {
            ++counters.events_published;
          } else {
            ++counters.event_failures;
          }
        }
      } catch (const std::exception& e) {
        ++counters.inference_errors;
        kLog.error(std::string("inference failed: ") + e.what(), {{"camera", item->camera_id}});
      }
    }
  }

  // --- supervisor ----------------------------------------------------------------------------
  void reconcile(const std::vector<CameraConfig>& listed) {
    std::vector<std::string> running;
    running.reserve(readers.size());
    for (const auto& r : readers) {
      running.push_back(r.first);
    }
    const CameraSelection selection = select_cameras(listed, running, options.max_cameras);
    note_left_out(selection.left_out);
    const std::vector<CameraConfig>& wanted = selection.run;
    for (auto it = readers.begin(); it != readers.end();) {
      const auto cfg = std::find_if(wanted.begin(), wanted.end(),
                                    [&](const CameraConfig& c) { return c.id == it->first; });
      if (cfg == wanted.end() || cfg->url != it->second->config().url) {
        kLog.info("camera stopped (removed or changed)", {{"camera", it->first}});
        it->second->stop();
        it = readers.erase(it);
      } else {
        ++it;
      }
    }
    for (const CameraConfig& cfg : wanted) {
      if (readers.count(cfg.id) != 0) {
        continue;
      }
      auto reader =
          std::make_unique<CameraReader>(cfg, options, open_source, queue, counters, preview);
      reader->start();
      readers.emplace(cfg.id, std::move(reader));
    }
  }

  // Warns once when a camera starts being left out (over max_cameras), not on every poll.
  void note_left_out(const std::vector<CameraConfig>& left_out) {
    std::set<std::string> now;
    for (const CameraConfig& c : left_out) {
      static_cast<void>(now.insert(c.id));
      if (left_out_ids.count(c.id) == 0U) {
        kLog.warn(
            "camera not started: MAX_ACTIVE_CAMERAS reached, switch another camera off",
            {{"camera", c.id}, {"name", c.name}, {"limit", std::to_string(options.max_cameras)}});
      }
    }
    left_out_ids = std::move(now);
    cameras_left_out.store(left_out_ids.size());
  }

  void log_stats() const {
    const EdgeStats s = snapshot();
    kLog.info("stats: cameras=" + std::to_string(s.cameras_running) + " left_out=" +
              std::to_string(s.cameras_left_out) + " read=" + std::to_string(s.frames_read) +
              " gated=" + std::to_string(s.frames_gated) + " queued=" +
              std::to_string(s.frames_queued) + " dropped=" + std::to_string(s.frames_dropped) +
              " inferred=" + std::to_string(s.frames_inferred) +
              " events=" + std::to_string(s.events_published) +
              " event_failures=" + std::to_string(s.event_failures) +
              " source_errors=" + std::to_string(s.source_errors) +
              " stream_lag_ms=" + std::to_string(s.stream_lag_ms));
  }

  [[nodiscard]] EdgeStats snapshot() const {
    EdgeStats s;
    s.frames_read = counters.frames_read.load();
    s.frames_gated = counters.frames_gated.load();
    s.frames_queued = counters.frames_queued.load();
    s.frames_dropped = counters.frames_dropped.load();
    s.frames_inferred = counters.frames_inferred.load();
    s.events_published = counters.events_published.load();
    s.event_failures = counters.event_failures.load();
    s.source_errors = counters.source_errors.load();
    s.inference_errors = counters.inference_errors.load();
    s.stream_lag_ms = counters.stream_lag_ms.load();
    s.cameras_running = cameras_running.load();
    s.cameras_left_out = cameras_left_out.load();
    return s;
  }

  void run(const std::atomic<bool>& stop) {
    inference_stop.store(false);
    std::thread inference([this] { infer_loop(); });
    // Stops every thread on every way out of this function, including an exception from the loop:
    // camera readers first (they feed the queue), then the inference thread. Without it, an
    // exception would destroy a joinable std::thread and terminate the process.
    struct StopThreads {
      Impl& self;
      std::thread& inference;
      StopThreads(const StopThreads&) = delete;
      StopThreads& operator=(const StopThreads&) = delete;
      StopThreads(StopThreads&&) = delete;
      StopThreads& operator=(StopThreads&&) = delete;
      ~StopThreads() {
        self.readers.clear();  // each reader's destructor stops and joins its thread
        self.cameras_running.store(0);
        self.inference_stop.store(true);
        self.queue.close();
        if (inference.joinable()) {
          inference.join();
        }
      }
    };
    {
      const StopThreads stop_threads{*this, inference};
      supervise(stop);
    }
    log_stats();
  }

  // Polls the camera directory and logs the counters until `stop` is set.
  void supervise(const std::atomic<bool>& stop) {
    auto next_poll = std::chrono::steady_clock::now();
    auto next_stats = std::chrono::steady_clock::now() + options.stats_interval;
    bool directory_failing = false;
    while (!stop.load()) {
      const auto now = std::chrono::steady_clock::now();
      if (now >= next_poll) {
        try {
          reconcile(directory.list());
          directory_failing = false;
        } catch (const DirectoryError& e) {
          if (!directory_failing) {
            kLog.error(std::string("camera list unavailable, keeping current cameras: ") +
                       e.what());
          }
          directory_failing = true;
        }
        cameras_running.store(readers.size());  // the truth, whether or not the poll succeeded
        next_poll = now + options.directory_poll;
      }
      if (now >= next_stats) {
        log_stats();
        next_stats = now + options.stats_interval;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  }

  EdgeOptions options;
  ICameraDirectory& directory;
  SourceFactory open_source;
  pipeline::IFrameAnalyzer& analyzer;
  EventPublisher publisher;
  FrameQueue queue;
  EdgeCounters counters;
  IFramePreview* preview;  // may be null
  std::atomic<std::size_t> cameras_running{0};
  std::atomic<std::size_t> cameras_left_out{0};
  std::set<std::string> left_out_ids;  // supervisor thread only
  std::atomic<bool> inference_stop{false};
  // Declared last so it is destroyed first: readers hold references to the members above.
  std::map<std::string, std::unique_ptr<CameraReader>> readers;  // supervisor thread only
};

EdgeService::EdgeService(EdgeOptions options, ICameraDirectory& directory,
                         SourceFactory open_source, pipeline::IFrameAnalyzer& analyzer,
                         IEventSink& sink, std::function<std::string()> event_ids, WallClock clock,
                         IFramePreview* preview)
    : impl_(std::make_unique<Impl>(std::move(options), directory, std::move(open_source), analyzer,
                                   sink, std::move(event_ids), std::move(clock), preview)) {}

EdgeService::~EdgeService() = default;

void EdgeService::run(const std::atomic<bool>& stop) { impl_->run(stop); }

EdgeStats EdgeService::stats() const { return impl_->snapshot(); }

}  // namespace sentinel::edge
