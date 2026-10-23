#include "edge/EdgeService.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <opencv2/imgcodecs.hpp>
#include <set>
#include <thread>
#include <utility>

#include "core/Base64.hpp"
#include "core/BoundedQueue.hpp"
#include "core/Log.hpp"

namespace sentinel::edge {
namespace {

struct QueuedFrame {
  std::string camera_id;
  cv::Mat bgr;
};

using namespace std::chrono_literals;

}  // namespace

struct EdgeService::Impl {
  // One reader thread per camera.
  struct Runner {
    CameraConfig config;
    std::atomic<bool> stop{false};
    std::mutex source_mutex;
    ingest::IFrameSource* current{
        nullptr};  // guarded by source_mutex; lets the supervisor interrupt
    std::thread thread;

    explicit Runner(CameraConfig c) : config(std::move(c)) {}
  };

  Impl(EdgeOptions o, ICameraDirectory& d, SourceFactory f, pipeline::AlprPipeline& p,
       IEventSink& s, std::function<std::string()> ids, WallClock c)
      : options(std::move(o)),
        directory(d),
        open_source(std::move(f)),
        pipeline(p),
        sink(s),
        event_ids(std::move(ids)),
        clock(std::move(c)),
        queue(options.queue_capacity) {}

  // --- camera reader thread ------------------------------------------------------------------
  void interruptible_sleep(Runner& r, std::chrono::milliseconds total) const {
    for (auto waited = 0ms; waited < total && !r.stop.load(); waited += 50ms)
      std::this_thread::sleep_for(50ms);
  }

  void read_camera(Runner& r) {
    ingest::SourceOptions source_options = options.source;
    source_options.cancel = &r.stop;  // also aborts a connection attempt in progress
    while (!r.stop.load()) {
      try {
        std::unique_ptr<ingest::IFrameSource> source = open_source(r.config, source_options);
        {
          const std::lock_guard<std::mutex> lock(r.source_mutex);
          r.current = source.get();
        }
        core::log_info("camera connected",
                       {{"camera", r.config.id},
                        {"decode", source->hardware_decoding() ? "hardware" : "software"}});
        ingest::MotionGate gate(options.motion);
        while (!r.stop.load()) {
          std::optional<ingest::Frame> frame = source->next();
          if (!frame) break;  // end of stream, or interrupted
          ++counters.frames_read;
          if (options.motion_gate && !gate.update(frame->bgr, frame->pts_seconds).pass) {
            ++counters.frames_gated;
            continue;
          }
          ++counters.frames_queued;
          if (queue.push({r.config.id, std::move(frame->bgr)})) ++counters.frames_dropped;
        }
        {
          const std::lock_guard<std::mutex> lock(r.source_mutex);
          r.current = nullptr;
        }
        if (!r.stop.load()) {
          core::log_warn("stream ended, reconnecting", {{"camera", r.config.id}});
          interruptible_sleep(r, options.reconnect_delay);
        }
      } catch (const ingest::SourceError& e) {
        {
          const std::lock_guard<std::mutex> lock(r.source_mutex);
          r.current = nullptr;
        }
        if (r.stop.load()) break;
        ++counters.source_errors;
        core::log_error(std::string("camera source error, retrying: ") + e.what(),
                        {{"camera", r.config.id}});
        interruptible_sleep(r, options.reconnect_delay);
      } catch (const std::exception& e) {
        {
          const std::lock_guard<std::mutex> lock(r.source_mutex);
          r.current = nullptr;
        }
        if (r.stop.load()) break;
        ++counters.source_errors;
        core::log_error(std::string("unexpected camera error: ") + e.what(),
                        {{"camera", r.config.id}});
        interruptible_sleep(r, options.reconnect_delay);
      }
    }
  }

  // --- inference thread ----------------------------------------------------------------------
  void infer_loop() {
    while (true) {
      std::optional<QueuedFrame> item = queue.pop(200ms);
      if (!item) {
        if (inference_stop.load()) return;
        continue;
      }
      try {
        const pipeline::FrameResult result = pipeline.process(item->camera_id, item->bgr);
        ++counters.frames_inferred;
        if (result.publish) publish_event(item->camera_id, item->bgr, result);
      } catch (const std::exception& e) {
        ++counters.inference_errors;
        core::log_error(std::string("inference failed: ") + e.what(),
                        {{"camera", item->camera_id}});
      }
    }
  }

  void publish_event(const std::string& camera_id, const cv::Mat& frame,
                     const pipeline::FrameResult& result) {
    std::vector<unsigned char> jpeg;
    cv::imencode(".jpg", frame, jpeg, {cv::IMWRITE_JPEG_QUALITY, options.jpeg_quality});

    events::DetectionEvent event;
    event.event_id = event_ids();
    event.camera_id = camera_id;
    event.timestamp = clock();
    event.detections = result.detections;
    event.situations = result.situations;
    event.frame_data = core::base64_encode(jpeg);
    try {
      sink.publish(event);
      ++counters.events_published;
    } catch (const std::exception& e) {
      ++counters.event_failures;
      core::log_error(std::string("event not delivered: ") + e.what());
    }
  }

  // --- supervisor ----------------------------------------------------------------------------
  void start_runner(const CameraConfig& cfg) {
    auto runner = std::make_unique<Runner>(cfg);
    Runner* raw = runner.get();
    raw->thread = std::thread([this, raw] { read_camera(*raw); });
    runners.emplace(cfg.id, std::move(runner));
    core::log_info("camera started", {{"camera", cfg.id}, {"source", core::redact_url(cfg.url)}});
  }

  void stop_runner(Runner& r) {
    r.stop.store(true);
    {
      const std::lock_guard<std::mutex> lock(r.source_mutex);
      if (r.current != nullptr) r.current->interrupt();
    }
    if (r.thread.joinable()) r.thread.join();
  }

  void reconcile(const std::vector<CameraConfig>& wanted) {
    std::set<std::string> wanted_ids;
    for (const CameraConfig& cfg : wanted) wanted_ids.insert(cfg.id);

    for (auto it = runners.begin(); it != runners.end();) {
      const auto cfg = std::find_if(wanted.begin(), wanted.end(),
                                    [&](const CameraConfig& c) { return c.id == it->first; });
      if (cfg == wanted.end() || cfg->url != it->second->config.url) {
        core::log_info("camera stopped (removed or changed)", {{"camera", it->first}});
        stop_runner(*it->second);
        it = runners.erase(it);
      } else {
        ++it;
      }
    }
    for (const CameraConfig& cfg : wanted) {
      if (runners.count(cfg.id) == 0) start_runner(cfg);
    }
  }

  void log_stats() const {
    const EdgeStats s = snapshot();
    core::log_info("stats: cameras=" + std::to_string(s.cameras_running) + " read=" +
                   std::to_string(s.frames_read) + " gated=" + std::to_string(s.frames_gated) +
                   " queued=" + std::to_string(s.frames_queued) +
                   " dropped=" + std::to_string(s.frames_dropped) +
                   " inferred=" + std::to_string(s.frames_inferred) +
                   " events=" + std::to_string(s.events_published) +
                   " event_failures=" + std::to_string(s.event_failures) +
                   " source_errors=" + std::to_string(s.source_errors));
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
    s.cameras_running = cameras_running.load();
    return s;
  }

  void run(const std::atomic<bool>& stop) {
    inference_stop.store(false);
    std::thread inference([this] { infer_loop(); });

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
          if (!directory_failing)
            core::log_error(std::string("camera list unavailable, keeping current cameras: ") +
                            e.what());
          directory_failing = true;
        }
        cameras_running.store(runners.size());  // the truth, whether or not the poll succeeded
        next_poll = now + options.directory_poll;
      }
      if (now >= next_stats) {
        log_stats();
        next_stats = now + options.stats_interval;
      }
      std::this_thread::sleep_for(50ms);
    }

    for (auto& entry : runners) stop_runner(*entry.second);
    runners.clear();
    cameras_running.store(0);
    inference_stop.store(true);
    queue.close();
    inference.join();
    log_stats();
  }

  struct Counters {
    std::atomic<std::uint64_t> frames_read{0};
    std::atomic<std::uint64_t> frames_gated{0};
    std::atomic<std::uint64_t> frames_queued{0};
    std::atomic<std::uint64_t> frames_dropped{0};
    std::atomic<std::uint64_t> frames_inferred{0};
    std::atomic<std::uint64_t> events_published{0};
    std::atomic<std::uint64_t> event_failures{0};
    std::atomic<std::uint64_t> source_errors{0};
    std::atomic<std::uint64_t> inference_errors{0};
  };

  EdgeOptions options;
  ICameraDirectory& directory;
  SourceFactory open_source;
  pipeline::AlprPipeline& pipeline;
  IEventSink& sink;
  std::function<std::string()> event_ids;
  WallClock clock;
  core::BoundedQueue<QueuedFrame> queue;
  std::map<std::string, std::unique_ptr<Runner>> runners;  // supervisor thread only
  Counters counters;
  std::atomic<std::size_t> cameras_running{0};
  std::atomic<bool> inference_stop{false};
};

EdgeService::EdgeService(EdgeOptions options, ICameraDirectory& directory,
                         SourceFactory open_source, pipeline::AlprPipeline& pipeline,
                         IEventSink& sink, std::function<std::string()> event_ids, WallClock clock)
    : impl_(std::make_unique<Impl>(std::move(options), directory, std::move(open_source), pipeline,
                                   sink, std::move(event_ids), std::move(clock))) {}

EdgeService::~EdgeService() = default;

void EdgeService::run(const std::atomic<bool>& stop) { impl_->run(stop); }

EdgeStats EdgeService::stats() const { return impl_->snapshot(); }

}  // namespace sentinel::edge
