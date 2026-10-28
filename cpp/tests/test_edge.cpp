// Edge service with fake cameras, fake models and a recording sink: threading, dynamic cameras,
// motion gating, overload behaviour and failure handling. No broker, no OpenVINO, no model files.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <thread>

#include "FakePipeline.hpp"
#include "core/Base64.hpp"
#include "edge/CameraDirectory.hpp"
#include "edge/EdgeService.hpp"

using namespace sentinel;
using namespace std::chrono_literals;

namespace {

// Camera stand-in: frame i has a bright square at a position depending on `moving` (static scenes
// repeat the same image). `delay` is the time between frames (interruptible).
class FakeSource final : public ingest::IFrameSource {
 public:
  FakeSource(bool moving, std::chrono::milliseconds delay, int max_frames,
             std::shared_ptr<std::atomic<bool>> interrupted_flag)
      : moving_(moving),
        delay_(delay),
        max_frames_(max_frames),
        flag_(std::move(interrupted_flag)) {}

  std::optional<ingest::Frame> next() override {
    for (auto waited = 0ms; waited < delay_; waited += 5ms) {
      if (interrupted_ || flag_->load()) return std::nullopt;
      std::this_thread::sleep_for(5ms);
    }
    if (interrupted_ || flag_->load() || (max_frames_ >= 0 && index_ >= max_frames_))
      return std::nullopt;
    cv::Mat img(180, 320, CV_8UC3, cv::Scalar(70, 80, 90));
    const int x = moving_ ? 10 + (index_ * 37) % 220 : 40;
    cv::rectangle(img, cv::Rect(x, 60, 60, 40), cv::Scalar(230, 230, 230), cv::FILLED);
    ingest::Frame f;
    f.bgr = img;
    f.pts_seconds = index_ * 0.2;
    ++index_;
    return f;
  }
  void interrupt() noexcept override {
    interrupted_ = true;
    flag_->store(true);
  }
  [[nodiscard]] bool hardware_decoding() const noexcept override { return false; }

 private:
  bool moving_;
  std::chrono::milliseconds delay_;
  int max_frames_;
  std::shared_ptr<std::atomic<bool>> flag_;
  std::atomic<bool> interrupted_{false};
  int index_{0};
};

class RecordingSink final : public edge::IEventSink {
 public:
  void publish(const events::DetectionEvent& event) override {
    if (fail) throw std::runtime_error("sink down");
    const std::lock_guard<std::mutex> lock(mutex_);
    events_.push_back(event);
  }
  std::vector<events::DetectionEvent> events() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return events_;
  }
  std::atomic<bool> fail{false};

 private:
  mutable std::mutex mutex_;
  std::vector<events::DetectionEvent> events_;
};

class MutableDirectory final : public edge::ICameraDirectory {
 public:
  std::vector<edge::CameraConfig> list() override {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (fail_) throw edge::DirectoryError("api down");
    return cameras_;
  }
  void set(std::vector<edge::CameraConfig> cams) {
    const std::lock_guard<std::mutex> lock(mutex_);
    cameras_ = std::move(cams);
  }
  void set_failing(bool f) {
    const std::lock_guard<std::mutex> lock(mutex_);
    fail_ = f;
  }

 private:
  std::mutex mutex_;
  std::vector<edge::CameraConfig> cameras_;
  bool fail_{false};
};

edge::EdgeOptions fast_options() {
  edge::EdgeOptions o;
  o.directory_poll = 30ms;
  o.reconnect_delay = 20ms;
  o.stats_interval = 1h;
  o.queue_capacity = 4;
  return o;
}

template <typename Pred>
bool wait_until(Pred pred, std::chrono::milliseconds timeout = 8s) {
  const auto end = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < end) {
    if (pred()) return true;
    std::this_thread::sleep_for(10ms);
  }
  return pred();
}

// Runs the service in a thread until `stop`.
struct Harness {
  MutableDirectory directory;
  RecordingSink sink;
  std::unique_ptr<pipeline::AlprPipeline> pipe;
  std::atomic<bool> stop{false};
  std::unique_ptr<edge::EdgeService> service;
  std::thread thread;
  std::atomic<int> opened{0};
  std::mutex flags_mutex;
  std::map<std::string, std::shared_ptr<std::atomic<bool>>> interrupted;  // per camera id

  Harness(edge::EdgeOptions options, edge::EdgeService::SourceFactory factory,
          std::unique_ptr<pipeline::AlprPipeline> pipeline = sentinel::testing::make_car_pipeline())
      : pipe(std::move(pipeline)) {
    int ids = 0;
    service = std::make_unique<edge::EdgeService>(
        std::move(options), directory, std::move(factory), *pipe, sink,
        [ids]() mutable { return "event-" + std::to_string(++ids); }, [] { return 1000.0; });
  }
  void start() {
    thread = std::thread([this] { service->run(stop); });
  }
  ~Harness() {
    stop.store(true);
    if (thread.joinable()) thread.join();
  }
};

edge::CameraConfig cam(const std::string& id) { return {id, id, "fake://" + id}; }

// A preview that remembers what the camera reader offered.
class RecordingPreview final : public edge::IFramePreview {
 public:
  void offer(const std::string& camera_id, const cv::Mat& bgr) override {
    const std::lock_guard<std::mutex> lock(mutex_);
    offered_.emplace_back(camera_id, bgr.size());
  }
  [[nodiscard]] std::vector<std::pair<std::string, cv::Size>> offered() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return offered_;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<std::pair<std::string, cv::Size>> offered_;
};

// Two pictures for every AI frame: the first carries both, the second only the dashboard picture.
class PreviewSource final : public ingest::IFrameSource {
 public:
  std::optional<ingest::Frame> next() override {
    if (index_ >= 6) return std::nullopt;
    ingest::Frame f;
    f.preview = cv::Mat(90, 160, CV_8UC3, cv::Scalar(1, 2, 3));
    if (index_ % 2 == 0) f.bgr = cv::Mat(180, 320, CV_8UC3, cv::Scalar(70, 80, 90));
    f.pts_seconds = index_ * 0.1;
    ++index_;
    return f;
  }
  void interrupt() noexcept override {}
  [[nodiscard]] bool hardware_decoding() const noexcept override { return false; }

 private:
  int index_{0};
};

}  // namespace

TEST(EdgeService, FramesFlowFromCameraThroughGatePipelineAndSink) {
  Harness h(fast_options(), [&](const edge::CameraConfig&, const ingest::SourceOptions&) {
    return std::make_unique<FakeSource>(true, 5ms, -1, std::make_shared<std::atomic<bool>>(false));
  });
  h.directory.set({cam("cam1")});
  h.start();

  ASSERT_TRUE(wait_until([&] { return !h.sink.events().empty(); })) << "an event must be published";
  const auto event = h.sink.events().front();
  EXPECT_EQ(event.camera_id, "cam1");
  EXPECT_EQ(event.event_id, "event-1");
  EXPECT_DOUBLE_EQ(event.timestamp, 1000.0);
  ASSERT_FALSE(event.detections.empty());
  EXPECT_EQ(event.detections[0].class_name, "car");

  // The attached frame is a real JPEG of the triggering frame.
  const auto bytes = core::base64_decode(event.frame_data);
  ASSERT_TRUE(bytes.has_value());
  const cv::Mat jpeg = cv::imdecode(*bytes, cv::IMREAD_COLOR);
  EXPECT_EQ(jpeg.size(), cv::Size(320, 180));

  const edge::EdgeStats s = h.service->stats();
  EXPECT_GT(s.frames_read, 0U);
  EXPECT_GT(s.frames_inferred, 0U);
  EXPECT_GE(s.events_published, 1U);
  EXPECT_EQ(s.cameras_running, 1U);
}

TEST(EdgeService, StaticScenesAreGatedBeforeInference) {
  Harness h(fast_options(), [&](const edge::CameraConfig&, const ingest::SourceOptions&) {
    return std::make_unique<FakeSource>(false, 2ms, -1, std::make_shared<std::atomic<bool>>(false));
  });
  h.directory.set({cam("cam1")});
  h.start();

  ASSERT_TRUE(wait_until([&] { return h.service->stats().frames_read >= 60; }));
  const edge::EdgeStats s = h.service->stats();
  EXPECT_GT(s.frames_gated, 40U) << "an unchanging picture must be dropped by the gate";
  EXPECT_LE(s.frames_queued, 5U) << "only the warm-up frames reach inference";
  EXPECT_EQ(s.frames_read, s.frames_gated + s.frames_queued);
}

TEST(EdgeService, CamerasStartAndStopWithTheDirectory) {
  std::mutex m;
  std::map<std::string, std::shared_ptr<std::atomic<bool>>> flags;
  std::atomic<int> opened{0};
  Harness h(fast_options(), [&](const edge::CameraConfig& c, const ingest::SourceOptions&) {
    auto flag = std::make_shared<std::atomic<bool>>(false);
    {
      const std::lock_guard<std::mutex> lock(m);
      flags[c.id] = flag;
    }
    ++opened;
    return std::make_unique<FakeSource>(true, 5ms, -1, flag);
  });
  h.directory.set({cam("A")});
  h.start();
  ASSERT_TRUE(wait_until([&] { return h.service->stats().cameras_running == 1; }));

  h.directory.set({cam("A"), cam("B")});
  ASSERT_TRUE(wait_until([&] { return h.service->stats().cameras_running == 2; }));

  h.directory.set({cam("B")});  // A removed: its source is interrupted and its thread joined
  ASSERT_TRUE(wait_until([&] { return h.service->stats().cameras_running == 1; }));
  {
    const std::lock_guard<std::mutex> lock(m);
    EXPECT_TRUE(flags["A"]->load()) << "the removed camera's source must be interrupted";
    EXPECT_FALSE(flags["B"]->load());
  }
  EXPECT_EQ(opened.load(), 2);

  // Changing a camera's URL restarts it.
  h.directory.set({edge::CameraConfig{"B", "B", "fake://elsewhere"}});
  ASSERT_TRUE(wait_until([&] { return opened.load() == 3; }));
}

TEST(EdgeService, ReconnectsAfterSourceErrors) {
  std::atomic<int> attempts{0};
  Harness h(fast_options(),
            [&](const edge::CameraConfig&,
                const ingest::SourceOptions&) -> std::unique_ptr<ingest::IFrameSource> {
              if (++attempts <= 2) throw ingest::SourceError("connection refused");
              return std::make_unique<FakeSource>(true, 5ms, -1,
                                                  std::make_shared<std::atomic<bool>>(false));
            });
  h.directory.set({cam("cam1")});
  h.start();
  ASSERT_TRUE(wait_until([&] { return h.service->stats().frames_inferred > 0; }));
  EXPECT_EQ(h.service->stats().source_errors, 2U);
  EXPECT_EQ(attempts.load(), 3);
}

TEST(EdgeService, EndOfStreamTriggersAReconnect) {
  std::atomic<int> opened{0};
  Harness h(fast_options(), [&](const edge::CameraConfig&, const ingest::SourceOptions&) {
    ++opened;
    return std::make_unique<FakeSource>(true, 2ms, /*max_frames=*/5,
                                        std::make_shared<std::atomic<bool>>(false));
  });
  h.directory.set({cam("cam1")});
  h.start();
  ASSERT_TRUE(wait_until([&] { return opened.load() >= 3; })) << "each ended stream is reopened";
}

TEST(EdgeService, SlowInferenceDropsOldFramesInsteadOfGrowing) {
  auto opts = fast_options();
  opts.queue_capacity = 2;
  opts.motion_gate = false;  // every frame is meant for the network
  Harness h(
      opts,
      [&](const edge::CameraConfig&, const ingest::SourceOptions&) {
        return std::make_unique<FakeSource>(true, 0ms, -1,
                                            std::make_shared<std::atomic<bool>>(false));
      },
      sentinel::testing::make_car_pipeline(0.5, /*detector_delay=*/25ms));
  h.directory.set({cam("cam1")});
  h.start();
  ASSERT_TRUE(wait_until([&] {
    return h.service->stats().frames_dropped > 20 && h.service->stats().frames_inferred > 0;
  }));
  const edge::EdgeStats s = h.service->stats();
  EXPECT_GT(s.frames_inferred, 0U);
  EXPECT_GE(s.frames_queued, s.frames_inferred + s.frames_dropped - 3)
      << "every queued frame was either inferred, dropped, or is waiting (at most capacity + 1)";
}

TEST(EdgeService, DirectoryOutageKeepsRunningCamerasAlive) {
  Harness h(fast_options(), [&](const edge::CameraConfig&, const ingest::SourceOptions&) {
    return std::make_unique<FakeSource>(true, 5ms, -1, std::make_shared<std::atomic<bool>>(false));
  });
  h.directory.set({cam("cam1")});
  h.start();
  ASSERT_TRUE(wait_until([&] { return h.service->stats().cameras_running == 1; }));

  h.directory.set_failing(true);
  std::this_thread::sleep_for(200ms);  // several failed polls (30 ms each) have happened by now
  const auto read_before = h.service->stats().frames_read;
  std::this_thread::sleep_for(300ms);
  EXPECT_EQ(h.service->stats().cameras_running, 1U) << "an unreachable API must not stop cameras";
  EXPECT_GT(h.service->stats().frames_read, read_before) << "and frames keep flowing";
}

TEST(EdgeService, FailingSinkIsCountedAndDoesNotStopTheService) {
  Harness h(fast_options(), [&](const edge::CameraConfig&, const ingest::SourceOptions&) {
    return std::make_unique<FakeSource>(true, 5ms, -1, std::make_shared<std::atomic<bool>>(false));
  });
  h.sink.fail = true;
  h.directory.set({cam("cam1")});
  h.start();
  ASSERT_TRUE(wait_until([&] { return h.service->stats().event_failures >= 1; }));
  const auto inferred = h.service->stats().frames_inferred;
  ASSERT_TRUE(wait_until([&] { return h.service->stats().frames_inferred > inferred + 3; }))
      << "still processing";
  EXPECT_EQ(h.service->stats().events_published, 0U);
}

TEST(EdgeService, StopsPromptlyEvenWhileACameraIsStillConnecting) {
  // The factory blocks "connecting" until the cancel flag from SourceOptions is raised.
  Harness h(fast_options(),
            [&](const edge::CameraConfig&,
                const ingest::SourceOptions& o) -> std::unique_ptr<ingest::IFrameSource> {
              while (!o.cancel->load()) std::this_thread::sleep_for(5ms);
              throw ingest::SourceError("cancelled while connecting");
            });
  h.directory.set({cam("cam1")});
  h.start();
  ASSERT_TRUE(wait_until([&] { return h.service->stats().cameras_running == 1; }));
  const auto begin = std::chrono::steady_clock::now();
  h.stop.store(true);
  h.thread.join();
  EXPECT_LT(std::chrono::steady_clock::now() - begin, 3s);
}

TEST(CameraDirectory, ParsesTheGoApiResponseAndFiltersInactiveCameras) {
  const std::string json = R"({"items":[
      {"id":"a","name":"Gate","rtsp_url":"rtsp://x/1","status":"active"},
      {"id":"b","name":"Off","rtsp_url":"rtsp://x/2","status":"inactive"},
      {"id":"c","name":"File","rtsp_url":"/videos/t.mp4"},
      {"id":"","rtsp_url":"rtsp://x/3"},
      {"id":"d"}],"total":5})";
  const auto cams = edge::parse_cameras_json(json);
  ASSERT_EQ(cams.size(), 2U);
  EXPECT_EQ(cams[0].id, "a");
  EXPECT_EQ(cams[0].url, "rtsp://x/1");
  EXPECT_EQ(cams[1].id, "c") << "a missing status counts as active";

  EXPECT_EQ(edge::parse_cameras_json(R"([{"id":"z","url":"/v.mp4"}])").size(), 1U)
      << "bare arrays and 'url' work too";
  EXPECT_THROW(static_cast<void>(edge::parse_cameras_json("not json")), edge::DirectoryError);
  EXPECT_THROW(static_cast<void>(edge::parse_cameras_json(R"({"cameras":1})")),
               edge::DirectoryError);
}

TEST(CompositeSink, OneFailingSinkDoesNotStopTheOthers) {
  struct Counting final : edge::IEventSink {
    explicit Counting(int* n, bool fail) : count(n), fails(fail) {}
    void publish(const events::DetectionEvent&) override {
      ++*count;
      if (fails) throw std::runtime_error("down");
    }
    int* count;
    bool fails;
  };
  int a = 0;
  int b = 0;
  std::vector<std::unique_ptr<edge::IEventSink>> sinks;
  sinks.push_back(std::make_unique<Counting>(&a, true));
  sinks.push_back(std::make_unique<Counting>(&b, false));
  edge::CompositeSink composite(std::move(sinks));
  EXPECT_THROW(composite.publish({}), std::runtime_error);
  EXPECT_EQ(a, 1);
  EXPECT_EQ(b, 1) << "the second sink still received the event";
}

TEST(CameraReader, PreviewPicturesGoToTheDashboardAndOnlyAiFramesAreCounted) {
  edge::EdgeOptions options = fast_options();
  options.motion_gate = false;
  options.source.preview_fps = 10.0;  // the source supplies its own preview pictures
  edge::EdgeCounters counters;
  edge::FrameQueue queue(8);
  RecordingPreview preview;
  const edge::SourceFactory factory = [](const edge::CameraConfig&, const ingest::SourceOptions&) {
    return std::make_unique<PreviewSource>();
  };
  {
    edge::CameraReader reader(cam("c1"), options, factory, queue, counters, &preview);
    reader.start();
    ASSERT_TRUE(wait_until([&] { return preview.offered().size() >= 6; }));
    reader.stop();
  }
  for (const auto& [id, size] : preview.offered()) {
    EXPECT_EQ(id, "c1");
    EXPECT_EQ(size, cv::Size(160, 90))
        << "the dashboard gets the preview picture, not the AI frame";
  }
  EXPECT_EQ(counters.frames_read.load(), 3U) << "only the 3 frames that carry an AI image count";
  EXPECT_EQ(counters.frames_queued.load(), 3U);
}
