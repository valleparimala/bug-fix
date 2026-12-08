// EventPublisher on a fake sink, and the edge service driven by a trivial IFrameAnalyzer
// (no models, no pipeline): the interfaces keep the camera / threading code testable on its own.

#include <gtest/gtest.h>

#include <atomic>
#include <mutex>
#include <opencv2/core.hpp>
#include <stdexcept>
#include <thread>

#include "Base64.h"
#include "CameraDirectory.h"
#include "EdgeService.h"
#include "EventPublisher.h"
#include "LogCapture.h"

using namespace sentinel;

namespace {

class CaptureSink final : public edge::IEventSink {
 public:
  bool fail{false};
  void publish(const events::DetectionEvent& event) override {
    if (fail) throw std::runtime_error("broker down");
    const std::lock_guard<std::mutex> lock(mutex_);
    received_.push_back(event);
  }
  // The service publishes from its own thread, so reads take the lock too.
  [[nodiscard]] std::vector<events::DetectionEvent> received() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return received_;
  }
  [[nodiscard]] std::size_t count() const { return received().size(); }

 private:
  mutable std::mutex mutex_;
  std::vector<events::DetectionEvent> received_;
};

pipeline::FrameResult one_car() {
  pipeline::FrameResult r;
  events::VehicleDetection d;
  d.class_name = "car";
  d.stable_vehicle_id = "cam_1";
  r.detections.push_back(d);
  r.situations = {"car"};
  r.publish = true;
  return r;
}

}  // namespace

TEST(EventPublisher, BuildsTheEventWithAJpegOfTheFrameAndDeliversIt) {
  CaptureSink sink;
  edge::EventPublisher publisher(
      sink, [n = 0]() mutable { return "evt-" + std::to_string(++n); }, [] { return 123.5; }, 85);
  const cv::Mat frame(48, 64, CV_8UC3, cv::Scalar(10, 100, 200));
  EXPECT_TRUE(publisher.publish("gate1", frame, one_car()));
  ASSERT_EQ(sink.count(), 1U);
  const events::DetectionEvent e = sink.received()[0];
  EXPECT_EQ(e.event_id, "evt-1");
  EXPECT_EQ(e.camera_id, "gate1");
  EXPECT_DOUBLE_EQ(e.timestamp, 123.5);
  EXPECT_EQ(e.situations, (std::vector<std::string>{"car"}));
  ASSERT_EQ(e.detections.size(), 1U);
  const auto jpeg = core::base64_decode(e.frame_data);
  ASSERT_TRUE(jpeg.has_value());
  ASSERT_GE(jpeg->size(), 3U);
  EXPECT_EQ((*jpeg)[0], 0xFF);  // JPEG start-of-image marker
  EXPECT_EQ((*jpeg)[1], 0xD8);
}

TEST(EventPublisher, LeavesYoungTracksOutOfTheEvent) {
  CaptureSink sink;
  edge::EventPublisher publisher(sink, [] { return "e"; }, [] { return 1.0; }, 85);
  const cv::Mat frame(48, 64, CV_8UC3, cv::Scalar(10, 100, 200));
  pipeline::FrameResult r = one_car();
  events::VehicleDetection flicker;
  flicker.class_name = "truck";
  flicker.stable_vehicle_id = "cam_2";
  flicker.mature = false;
  r.detections.push_back(flicker);
  EXPECT_TRUE(publisher.publish("cam", frame, r));
  ASSERT_EQ(sink.count(), 1U);
  ASSERT_EQ(sink.received()[0].detections.size(), 1U);
  EXPECT_EQ(sink.received()[0].detections[0].stable_vehicle_id, "cam_1");
}

TEST(EventPublisher, ADeliveryFailureIsReportedNotThrown) {
  CaptureSink sink;
  sink.fail = true;
  edge::EventPublisher publisher(sink, [] { return "e"; }, [] { return 1.0; }, 85);
  const cv::Mat frame(16, 16, CV_8UC3, cv::Scalar(0, 0, 0));
  EXPECT_NO_THROW({ EXPECT_FALSE(publisher.publish("cam", frame, one_car())); });
  sink.fail = false;
  EXPECT_TRUE(publisher.publish("cam", frame, one_car()));
}

// Each delivered event writes one line naming its vehicles with their plate and plate status; an
// event that was not delivered writes none (its failure is logged instead).
TEST(EventPublisher, LogsEachDeliveredEventWithItsVehiclesPlates) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  CaptureSink sink;
  edge::EventPublisher publisher(sink, [] { return "evt-9"; }, [] { return 1.0; }, 85);
  const cv::Mat frame(16, 16, CV_8UC3, cv::Scalar(0, 0, 0));
  pipeline::FrameResult r = one_car();
  r.detections[0].license_plate = "MH12AB1234";
  r.detections[0].plate_status = "locked";
  events::VehicleDetection bus;
  bus.class_name = "bus";
  bus.stable_vehicle_id = "cam_2";
  bus.plate_status = "voting";
  r.detections.push_back(bus);

  sink.fail = true;
  EXPECT_FALSE(publisher.publish("gate1", frame, r));
  EXPECT_TRUE(cap.with_msg("event published").empty());

  sink.fail = false;
  EXPECT_TRUE(publisher.publish("gate1", frame, r));
  const auto lines = cap.with_msg("event published");
  ASSERT_EQ(lines.size(), 1U);
  EXPECT_EQ(lines[0]["camera"], "gate1");
  EXPECT_EQ(lines[0]["event"], "evt-9");
  EXPECT_EQ(lines[0]["count"], "2");
  EXPECT_EQ(lines[0]["vehicles"], "cam_1 car MH12AB1234 locked; cam_2 bus - voting");
}

namespace {

class CountingAnalyzer final : public pipeline::IFrameAnalyzer {
 public:
  std::atomic<int> frames{0};
  pipeline::FrameResult process(const std::string&, const cv::Mat&, const cv::Mat&) override {
    ++frames;
    return one_car();
  }
};

class OneCameraDirectory final : public edge::ICameraDirectory {
 public:
  std::vector<edge::CameraConfig> list() override { return {{"cam1", "Camera 1", "synthetic"}}; }
};

class SyntheticSource final : public ingest::IFrameSource {
 public:
  std::optional<ingest::Frame> next() override {
    if (stopped_.load()) return std::nullopt;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    ingest::Frame f;
    f.bgr = cv::Mat(48, 64, CV_8UC3, cv::Scalar(static_cast<double>(index_ % 2 == 0 ? 0 : 255)));
    f.pts_seconds = static_cast<double>(index_++) * 0.2;
    return f;
  }
  void interrupt() noexcept override { stopped_.store(true); }
  [[nodiscard]] bool hardware_decoding() const noexcept override { return false; }

 private:
  std::atomic<bool> stopped_{false};
  int index_{0};
};

}  // namespace

TEST(EdgeService, RunsAnyFrameAnalyzerAndPublishesItsEvents) {
  CountingAnalyzer analyzer;
  CaptureSink sink;
  OneCameraDirectory directory;
  edge::EdgeOptions options;
  options.motion_gate = false;
  options.directory_poll = std::chrono::milliseconds(20);
  options.stats_interval = std::chrono::milliseconds(60000);
  edge::EdgeService service(
      options, directory,
      [](const edge::CameraConfig&, const ingest::SourceOptions&) {
        return std::make_unique<SyntheticSource>();
      },
      analyzer, sink, [n = 0]() mutable { return "evt-" + std::to_string(++n); },
      [] { return 1.0; });

  std::atomic<bool> stop{false};
  std::thread runner([&] { service.run(stop); });
  for (int i = 0; i < 400 && sink.count() < 3; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  stop.store(true);
  runner.join();

  EXPECT_GE(analyzer.frames.load(), 3);
  EXPECT_GE(service.stats().events_published, 3U);
  EXPECT_EQ(service.stats().cameras_running, 0U) << "everything is stopped after run() returns";
}
