#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "FramePreview.h"
#include "LogCapture.h"

namespace {

using sentinel::edge::make_preview;
using sentinel::edge::PreviewOptions;
using sentinel::worker::IMessagePublisher;
using sentinel::worker::TransportError;

struct Sent {
  std::string key;
  std::string body;
};

// A broker stand-in shared by every connection the preview makes.
struct FakeBroker {
  std::mutex mutex;
  std::vector<Sent> sent;
  int connects{0};
  int fail_next_publishes{0};
  bool viewer{true};  // false: no queue is bound, the broker returns every picture

  [[nodiscard]] std::size_t count() {
    const std::lock_guard<std::mutex> lock(mutex);
    return sent.size();
  }
};

class FakePublisher final : public IMessagePublisher {
 public:
  explicit FakePublisher(FakeBroker& broker) : broker_(broker) {}
  void publish(const std::string& key, const std::string& body) override {
    const std::lock_guard<std::mutex> lock(broker_.mutex);
    if (broker_.fail_next_publishes > 0) {
      --broker_.fail_next_publishes;
      throw TransportError("connection reset");
    }
    broker_.sent.push_back({key, body});
  }
  [[nodiscard]] bool publish_if_routed(const std::string& key, const std::string& body) override {
    publish(key, body);
    const std::lock_guard<std::mutex> lock(broker_.mutex);
    return broker_.viewer;
  }

 private:
  FakeBroker& broker_;
};

bool wait_for(FakeBroker& broker, std::size_t n) {
  for (int i = 0; i < 200; ++i) {
    if (broker.count() >= n) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

struct Rig {
  FakeBroker broker;
  std::atomic<double> clock{1000.0};
  std::unique_ptr<sentinel::edge::IFramePreview> preview;

  explicit Rig(double fps = 2.0) {
    PreviewOptions options;
    options.fps = fps;
    preview = make_preview(
        [this] {
          {
            const std::lock_guard<std::mutex> lock(broker.mutex);
            ++broker.connects;
          }
          return std::unique_ptr<IMessagePublisher>(std::make_unique<FakePublisher>(broker));
        },
        options, [this] { return clock.load(); });
  }
};

const cv::Mat kFrame(72, 128, CV_8UC3, cv::Scalar(10, 120, 200));

}  // namespace

TEST(FramePreview, PublishesTheGoIngestionMessageOnTheCameraRoutingKey) {
  Rig rig;
  rig.preview->offer("cam-1", kFrame);
  ASSERT_TRUE(wait_for(rig.broker, 1));
  EXPECT_EQ(rig.broker.sent[0].key, "frames.full.cam-1");
  const auto j = nlohmann::json::parse(rig.broker.sent[0].body);
  EXPECT_EQ(j.at("camera_id"), "cam-1");
  EXPECT_EQ(j.at("width"), 128);
  EXPECT_EQ(j.at("height"), 72);
  EXPECT_EQ(j.at("frame_seq"), 0);
  EXPECT_DOUBLE_EQ(j.at("timestamp").get<double>(), 1000.0);
  EXPECT_GT(j.at("frame_data").get<std::string>().size(), 100U) << "base64 JPEG";
}

TEST(FramePreview, ThrottlesPerCameraToTheConfiguredRate) {
  Rig rig(2.0);  // one picture every 0.5 s per camera
  for (int i = 0; i < 20; ++i) {
    rig.preview->offer("cam-1", kFrame);  // 20 frames at the same instant: only the first counts
  }
  rig.preview->offer("cam-2", kFrame);  // another camera has its own budget
  ASSERT_TRUE(wait_for(rig.broker, 2));
  rig.clock = 1000.3;
  rig.preview->offer("cam-1", kFrame);  // still inside the interval
  rig.clock = 1000.6;
  rig.preview->offer("cam-1", kFrame);  // due again
  ASSERT_TRUE(wait_for(rig.broker, 3));
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT_EQ(rig.broker.count(), 3U);
  const auto last = nlohmann::json::parse(rig.broker.sent.back().body);
  EXPECT_EQ(last.at("frame_seq"), 1) << "the sequence counts delivered pictures per camera";
}

TEST(FramePreview, ZeroFpsDisablesIt) {
  Rig rig(0.0);
  EXPECT_EQ(rig.preview, nullptr);
}

TEST(FramePreview, ReconnectsOnceAfterABrokerError) {
  Rig rig;
  rig.broker.fail_next_publishes = 1;
  rig.preview->offer("cam-1", kFrame);
  ASSERT_TRUE(wait_for(rig.broker, 1)) << "the retry on a fresh connection delivers the picture";
  const std::lock_guard<std::mutex> lock(rig.broker.mutex);
  EXPECT_EQ(rig.broker.connects, 2);
}

TEST(FramePreview, AnEmptyImageIsIgnoredAndShutdownIsClean) {
  {
    Rig rig;
    rig.preview->offer("cam-1", cv::Mat());
    EXPECT_EQ(rig.broker.count(), 0U);
  }  // destroying the preview joins its worker without hanging
  SUCCEED();
}

TEST(FramePreview, ShrinksWidePicturesToTheConfiguredWidth) {
  FakeBroker broker;
  PreviewOptions options;
  options.fps = 10.0;
  options.width = 64;
  auto preview = make_preview(
      [&broker] {
        return std::unique_ptr<IMessagePublisher>(std::make_unique<FakePublisher>(broker));
      },
      options, [] { return 5.0; });
  preview->offer("cam-1", kFrame);  // 128x72 -> 64x36
  ASSERT_TRUE(wait_for(broker, 1));
  const auto j = nlohmann::json::parse(broker.sent[0].body);
  EXPECT_EQ(j.at("width"), 64);
  EXPECT_EQ(j.at("height"), 36);
}

// With the broker down, shutting down must not send (and wait on) every queued picture: before the
// fix, a full queue against an unreachable broker kept the process alive for over a minute.
TEST(FramePreview, ShutdownDropsPendingPicturesInsteadOfSendingThem) {
  std::atomic<int> attempts{0};
  struct SlowFailingPublisher final : IMessagePublisher {
    explicit SlowFailingPublisher(std::atomic<int>& a) : attempts(a) {}
    void publish(const std::string&, const std::string&) override {
      ++attempts;
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      throw TransportError("broker unreachable");
    }
    std::atomic<int>& attempts;
  };
  PreviewOptions options;
  options.fps = 1.0;
  options.queue_capacity = 8;
  auto preview = make_preview(
      [&attempts] {
        return std::unique_ptr<IMessagePublisher>(std::make_unique<SlowFailingPublisher>(attempts));
      },
      options, [] { return 1.0; });
  for (int cam = 0; cam < 8; ++cam) {
    preview->offer("cam-" + std::to_string(cam), kFrame);  // fills the queue
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));  // the worker is inside a send now
  const auto t0 = std::chrono::steady_clock::now();
  preview.reset();
  const auto took = std::chrono::steady_clock::now() - t0;
  EXPECT_LT(took, std::chrono::milliseconds(1000))
      << "only the send already in progress may finish";
  EXPECT_LE(attempts.load(), 2) << "no new sends after shutdown began";
}

// Reported: every camera's pictures were resized, JPEG-encoded and published 10 times a second even
// with nobody looking at the dashboard. Now the broker's "no queue took it" pauses the camera; only
// a test picture every 2 s goes out, and the first one a viewer receives resumes the full rate.
TEST(FramePreview, PausesCamerasNobodyWatchesAndResumesWhenAViewerComes) {
  sentinel::testing::LogCapture cap;
  sentinel::core::set_log_level(sentinel::core::LogLevel::kInfo);
  Rig rig(10.0);
  {
    const std::lock_guard<std::mutex> lock(rig.broker.mutex);
    rig.broker.viewer = false;
  }
  rig.preview->offer("cam-1", kFrame);  // t = 1000: sent, returned by the broker -> paused
  ASSERT_TRUE(wait_for(rig.broker, 1));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  for (int i = 1; i <= 100; ++i) {  // 10 s at 10 fps with nobody watching
    rig.clock = 1000.0 + 0.1 * i;
    rig.preview->offer("cam-1", kFrame);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  const std::size_t while_unwatched = rig.broker.count();
  EXPECT_GE(while_unwatched, 5U);
  EXPECT_LE(while_unwatched, 7U) << "1 + a test picture every 2 s, instead of 100";

  {
    const std::lock_guard<std::mutex> lock(rig.broker.mutex);
    rig.broker.viewer = true;  // the dashboard opens the camera
  }
  for (int i = 101; i <= 140; ++i) {  // 4 s more
    rig.clock = 1000.0 + 0.1 * i;
    rig.preview->offer("cam-1", kFrame);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT_GE(rig.broker.count() - while_unwatched, 15U) << "the next test picture resumed 10 fps";
  EXPECT_EQ(cap.with_msg("live view paused: nobody is watching").size(), 1U);
  EXPECT_EQ(cap.with_msg("live view resumed: a viewer is watching").size(), 1U);
}

// EDGE_PREVIEW_IDLE_PROBE_SECONDS=0: every picture is sent and no pause is reported (the log said
// "paused" while pictures kept going out).
TEST(FramePreview, WithPausingOffNothingIsPausedOrReported) {
  sentinel::testing::LogCapture cap;
  sentinel::core::set_log_level(sentinel::core::LogLevel::kInfo);
  FakeBroker broker;
  broker.viewer = false;
  std::atomic<double> clock{1000.0};
  PreviewOptions options;
  options.fps = 10.0;
  options.idle_probe_seconds = 0.0;
  auto preview = make_preview(
      [&broker] {
        return std::unique_ptr<IMessagePublisher>(std::make_unique<FakePublisher>(broker));
      },
      options, [&clock] { return clock.load(); });
  for (int i = 0; i < 20; ++i) {
    clock = 1000.0 + 0.1 * i;
    preview->offer("cam-1", kFrame);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  ASSERT_TRUE(wait_for(broker, 15)) << "all sent (the 8-picture queue may drop a few under load)";
  EXPECT_TRUE(cap.with_msg("live view paused: nobody is watching").empty());
}
