// Worker logic with a fake broker: message handling, ack / no-ack rules, publish, reconnect loop,
// graceful shutdown. No RabbitMQ, models or OpenVINO needed.

#include <gtest/gtest.h>

#include <atomic>
#include <deque>
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <thread>

#include "Base64.h"
#include "Uuid.h"
#include "Worker.h"

using namespace sentinel;
using namespace sentinel::worker;

namespace {

class FakeTransport final : public ITransport {
 public:
  std::deque<Delivery> inbox;
  std::vector<std::uint64_t> acked;
  std::vector<std::pair<std::string, std::string>> published;
  bool fail_publish{false};
  std::function<void()> on_empty;  // called when next() finds nothing

  std::optional<Delivery> next(std::chrono::milliseconds) override {
    if (inbox.empty()) {
      if (on_empty) on_empty();
      return std::nullopt;
    }
    Delivery d = inbox.front();
    inbox.pop_front();
    return d;
  }
  void ack(std::uint64_t tag) override { acked.push_back(tag); }
  void publish(const std::string& key, const std::string& body) override {
    if (fail_publish) throw TransportError("connection lost");
    published.emplace_back(key, body);
  }
};

std::string jpeg_base64() {
  const cv::Mat img(48, 64, CV_8UC3, cv::Scalar(10, 100, 200));
  std::vector<unsigned char> buf;
  EXPECT_TRUE(cv::imencode(".jpg", img, buf));
  return core::base64_encode(buf);
}

std::string message(const std::string& camera, const std::string& frame_b64, double ts = 5.0) {
  return nlohmann::json{{"camera_id", camera}, {"timestamp", ts}, {"frame_data", frame_b64}}.dump();
}

struct Rig {
  int handler_calls{0};
  bool handler_publishes{true};
  bool handler_throws{false};
  std::string last_camera;
  cv::Size last_size;
  Worker worker;

  Rig()
      : worker(
            [this](const std::string& cam, const cv::Mat& frame) {
              ++handler_calls;
              last_camera = cam;
              last_size = frame.size();
              if (handler_throws) throw std::runtime_error("boom");
              pipeline::FrameResult r;
              r.publish = handler_publishes;
              events::VehicleDetection d;
              d.class_name = "car";
              d.stable_vehicle_id = cam + "_00000001";
              r.detections.push_back(d);
              r.situations = {"car"};
              return r;
            },
            "events.detection", [n = 0]() mutable { return "event-" + std::to_string(++n); },
            [] { return 99.0; }) {}
};

}  // namespace

TEST(Worker, ValidMessagePublishesAnEventAndAcks) {
  Rig rig;
  FakeTransport t;
  const std::string frame = jpeg_base64();
  rig.worker.handle(t, {7, message("cam1", frame, 12.5)});

  EXPECT_EQ(rig.last_camera, "cam1");
  EXPECT_EQ(rig.last_size, cv::Size(64, 48));
  ASSERT_EQ(t.published.size(), 1U);
  EXPECT_EQ(t.published[0].first, "events.detection");
  const auto event = nlohmann::json::parse(t.published[0].second);
  EXPECT_EQ(event["event_id"], "event-1");
  EXPECT_EQ(event["camera_id"], "cam1");
  EXPECT_DOUBLE_EQ(event["timestamp"].get<double>(), 12.5);
  EXPECT_EQ(event["frame_data"], frame) << "the input frame is passed through unchanged";
  EXPECT_EQ(event["situations"][0], "car");
  EXPECT_EQ(t.acked, std::vector<std::uint64_t>{7});
  EXPECT_EQ(rig.worker.stats().events_published, 1U);
}

TEST(Worker, NoPublishWhenThePipelineSaysSo) {
  Rig rig;
  rig.handler_publishes = false;
  FakeTransport t;
  rig.worker.handle(t, {1, message("cam1", jpeg_base64())});
  EXPECT_TRUE(t.published.empty());
  EXPECT_EQ(t.acked, std::vector<std::uint64_t>{1});
}

TEST(Worker, MissingTimestampDefaultsToTheClock) {
  Rig rig;
  FakeTransport t;
  const auto body = nlohmann::json{{"camera_id", "cam1"}, {"frame_data", jpeg_base64()}}.dump();
  rig.worker.handle(t, {1, body});
  ASSERT_EQ(t.published.size(), 1U);
  EXPECT_DOUBLE_EQ(nlohmann::json::parse(t.published[0].second)["timestamp"].get<double>(), 99.0);
}

TEST(Worker, MalformedMessagesAreAckedAndCountedNotRetried) {
  Rig rig;
  FakeTransport t;
  rig.worker.handle(t, {1, "this is not json"});
  rig.worker.handle(t, {2, R"({"timestamp": 1})"});  // no camera_id
  rig.worker.handle(t, {3, message("cam1", "!!!not-base64!!!")});
  rig.worker.handle(t, {4, message("cam1", core::base64_encode(std::vector<unsigned char>{
                                               1, 2, 3, 4}))});  // not an image

  EXPECT_EQ(t.acked, (std::vector<std::uint64_t>{1, 2, 3, 4}));
  EXPECT_EQ(rig.handler_calls, 0);
  EXPECT_TRUE(t.published.empty());
  EXPECT_EQ(rig.worker.stats().bad_messages, 4U);
}

TEST(Worker, PipelineExceptionIsLoggedAndTheMessageAcked) {
  Rig rig;
  rig.handler_throws = true;
  FakeTransport t;
  rig.worker.handle(t, {1, message("cam1", jpeg_base64())});
  EXPECT_EQ(t.acked, std::vector<std::uint64_t>{1});
  EXPECT_EQ(rig.worker.stats().processing_errors, 1U);
}

TEST(Worker, LostConnectionWhilePublishingLeavesTheMessageUnacked) {
  Rig rig;
  FakeTransport t;
  t.fail_publish = true;
  EXPECT_THROW(rig.worker.handle(t, {1, message("cam1", jpeg_base64())}), TransportError);
  EXPECT_TRUE(t.acked.empty()) << "unacked messages are redelivered by the broker after reconnect";
}

TEST(Worker, RunConsumesUntilStopAndReconnectsAfterAFailure) {
  Rig rig;
  std::atomic<bool> stop{false};
  int connects = 0;
  std::vector<FakeTransport*> transports;
  const std::string frame = jpeg_base64();

  const auto connect = [&]() -> std::unique_ptr<ITransport> {
    ++connects;
    if (connects == 1) throw TransportError("broker not up yet");
    auto t = std::make_unique<FakeTransport>();
    t->inbox.push_back({10, message("cam1", frame)});
    t->inbox.push_back({11, message("cam2", frame)});
    t->on_empty = [&stop] { stop.store(true); };  // stop once the queue is drained
    transports.push_back(t.get());
    return t;
  };

  rig.worker.run(connect, stop, std::chrono::milliseconds(10));
  EXPECT_EQ(connects, 2) << "first attempt failed, second succeeded";
  EXPECT_EQ(rig.handler_calls, 2);
  EXPECT_EQ(rig.worker.stats().messages, 2U);
}

TEST(Worker, StopFlagEndsTheLoopWhileWaitingToReconnect) {
  Rig rig;
  std::atomic<bool> stop{false};
  std::thread stopper([&stop] {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    stop.store(true);
  });
  const auto begin = std::chrono::steady_clock::now();
  rig.worker.run([]() -> std::unique_ptr<ITransport> { throw TransportError("down"); }, stop,
                 std::chrono::seconds(30));
  stopper.join();
  EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(5))
      << "must not sleep the full retry delay";
}

TEST(Base64, Rfc4648Vectors) {
  const auto enc = [](const std::string& s) {
    return core::base64_encode(std::vector<unsigned char>(s.begin(), s.end()));
  };
  EXPECT_EQ(enc(""), "");
  EXPECT_EQ(enc("f"), "Zg==");
  EXPECT_EQ(enc("fo"), "Zm8=");
  EXPECT_EQ(enc("foo"), "Zm9v");
  EXPECT_EQ(enc("foob"), "Zm9vYg==");
  EXPECT_EQ(enc("fooba"), "Zm9vYmE=");
  EXPECT_EQ(enc("foobar"), "Zm9vYmFy");
  for (const std::string s : {"", "f", "fo", "foo", "foob", "fooba", "foobar"}) {
    const auto dec = core::base64_decode(enc(s));
    ASSERT_TRUE(dec.has_value());
    EXPECT_EQ(std::string(dec->begin(), dec->end()), s);
  }
}

TEST(Base64, RoundTripsBinaryAndRejectsGarbage) {
  std::vector<unsigned char> data(1000);
  for (std::size_t i = 0; i < data.size(); ++i)
    data[i] = static_cast<unsigned char>((i * 37 + 11) % 256);
  EXPECT_EQ(core::base64_decode(core::base64_encode(data)),
            std::optional<std::vector<unsigned char>>(data));

  EXPECT_FALSE(core::base64_decode("Zm9v!mFy"));   // invalid character
  EXPECT_FALSE(core::base64_decode("Zg==Zg"));     // data after padding, no trailing padding
  EXPECT_FALSE(core::base64_decode("Zm9vY"));      // dangling bits
  EXPECT_TRUE(core::base64_decode("Zm9v\nYmFy"));  // whitespace tolerated
}

TEST(Uuid, ProducesVersion4Identifiers) {
  core::UuidGenerator gen;
  const std::string id = gen.next();
  ASSERT_EQ(id.size(), 36U);
  EXPECT_EQ(id[8], '-');
  EXPECT_EQ(id[13], '-');
  EXPECT_EQ(id[14], '4') << "version nibble";
  EXPECT_TRUE(id[19] == '8' || id[19] == '9' || id[19] == 'a' || id[19] == 'b') << "variant bits";
  EXPECT_NE(gen.next(), gen.next());
  core::UuidGenerator a(42);
  core::UuidGenerator b(42);
  EXPECT_EQ(a.next(), b.next()) << "seeded generators are reproducible";
}

#include "AmqpTransport.h"

TEST(AmqpTransport, EmptyVhostMeansTheDefaultVhost) {
  EXPECT_EQ(worker::effective_vhost(""), "/");
  EXPECT_EQ(worker::effective_vhost(nullptr), "/");
  EXPECT_EQ(worker::effective_vhost("/"), "/");
  EXPECT_EQ(worker::effective_vhost("sentinel"), "sentinel");
}

// ---- frame budget (DETECT_EVERY_N_FRAMES / MAX_FRAME_LAG_SEC): dropped before decode, still acked
// ----

#include "Config.h"

namespace {
core::AppConfig budget_config(const std::string& key, const std::string& value) {
  return core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    if (name == key) return value;
    return std::nullopt;
  });
}
}  // namespace

TEST(Worker, FrameBudgetStrideDropsFramesBeforeDecodingButAcksThem) {
  Rig rig;
  const auto stats = std::make_shared<pipeline::PipelineStats>(0.0);
  rig.worker.set_frame_budget(budget_config("DETECT_EVERY_N_FRAMES", "3"), stats);
  FakeTransport t;
  const std::string frame = jpeg_base64();
  for (std::uint64_t i = 1; i <= 6; ++i) rig.worker.handle(t, {i, message("cam1", frame)});

  EXPECT_EQ(rig.handler_calls, 2) << "every 3rd frame is processed";
  EXPECT_EQ(t.acked.size(), 6U) << "dropped frames are acknowledged";
  // The fake handler does not count processed frames (the real pipeline does): only drops show
  // here.
  EXPECT_EQ(stats->counter("frames_in"), 4);
  EXPECT_EQ(stats->counter("drop_stride"), 4);
  EXPECT_EQ(stats->calls("decode"), 2) << "dropped frames are never decoded";
}

TEST(Worker, FrameBudgetDropsStaleFramesWithoutTouchingTheJpeg) {
  Rig rig;
  const auto stats = std::make_shared<pipeline::PipelineStats>(0.0);
  rig.worker.set_frame_budget(budget_config("MAX_FRAME_LAG_SEC", "2.0"), stats);
  FakeTransport t;
  // The rig's clock says "now" is 99 s: a frame stamped 5 s is 94 s late, one stamped 98.5 is
  // fresh.
  rig.worker.handle(t, {1, message("cam1", "not even base64", 5.0)});
  rig.worker.handle(t, {2, message("cam1", jpeg_base64(), 98.5)});

  EXPECT_EQ(stats->counter("drop_lag"), 1);
  EXPECT_EQ(rig.handler_calls, 1);
  EXPECT_EQ(rig.worker.stats().bad_messages, 0U) << "the stale frame was dropped before decoding";
  EXPECT_EQ(t.acked.size(), 2U);
}
