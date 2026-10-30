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
