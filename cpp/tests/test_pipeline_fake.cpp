// Pipeline tests with fake models: the whole per-frame flow (detect -> track -> ids -> plate ->
// OCR -> voting -> publish gate) without OpenVINO or model files, so it runs in CI and under ASan.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>

#include "AlprPipeline.h"
#include "DetectorEngine.h"
#include "EventJson.h"
#include "FakeModel.h"
#include "OcrEngine.h"

using namespace sentinel;
using sentinel::testing::FakeModel;
using sentinel::testing::make_tensor;
using sentinel::testing::Probe;

namespace {

constexpr std::size_t kClasses = 17;  // 0 person, 1..15 vehicles, 16 number plate

core::AppConfig default_config() {
  return core::AppConfig::from_env([](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    return std::nullopt;
  });
}

// A detector fake that returns the box + class chosen by `next()`; empty box vector = nothing
// found.
struct Found {
  std::vector<float> box;  // x1, y1, x2, y2
  std::size_t cls{1};
  float score{0.9F};
};

std::unique_ptr<infer::DetectorEngine> fake_detector(
    std::function<Found()> next, std::shared_ptr<Probe> probe = std::make_shared<Probe>()) {
  return std::make_unique<infer::DetectorEngine>(
      std::make_unique<FakeModel>(
          probe,
          [next = std::move(next)] {
            const Found f = next();
            if (f.box.empty()) {
              return std::vector<infer::Tensor>{
                  make_tensor({1, 1, 4}, {0, 0, 0, 0}),
                  make_tensor({1, kClasses, 1}, std::vector<float>(kClasses, 0.0F))};
            }
            std::vector<float> scores(kClasses, 0.0F);
            scores[f.cls] = f.score;
            return std::vector<infer::Tensor>{make_tensor({1, 1, 4}, f.box),
                                              make_tensor({1, kClasses, 1}, scores)};
          }),
      640);
}

// OCR fake whose output decodes to `text` using a dictionary of 0-9A-Z.
struct OcrFixture {
  std::filesystem::path dict;
  std::unique_ptr<infer::OcrEngine> engine;
  int calls{0};
};

std::unique_ptr<infer::OcrEngine> fake_ocr(const std::string& text, float conf,
                                           const std::filesystem::path& dict_path) {
  {
    std::ofstream out(dict_path);
    for (char c = '0'; c <= '9'; ++c) out << c << "\n";
    for (char c = 'A'; c <= 'Z'; ++c) out << c << "\n";
  }
  const std::size_t classes = 1 + 36 + 1;  // blank + dictionary + space
  std::vector<float> probs;
  for (const char c : text) {
    std::vector<float> step(classes, 0.0F);
    const std::size_t idx =
        (c >= 'A') ? static_cast<std::size_t>(c - 'A') + 11 : static_cast<std::size_t>(c - '0') + 1;
    step[idx] = conf;
    probs.insert(probs.end(), step.begin(), step.end());
  }
  auto probe = std::make_shared<Probe>();
  return std::make_unique<infer::OcrEngine>(
      std::make_unique<FakeModel>(probe,
                                  [=] {
                                    return std::vector<infer::Tensor>{
                                        make_tensor({1, text.size(), classes}, probs)};
                                  }),
      dict_path.string());
}

struct Rig {
  std::unique_ptr<pipeline::AlprPipeline> pipeline;
  std::shared_ptr<Probe> plate_probe = std::make_shared<Probe>();
  double now{0.0};
  int frame_no{0};
  std::filesystem::path dict =
      std::filesystem::temp_directory_path() / "sentinel_pipeline_dict.txt";
};

// vehicle: a car that drifts 4 px per frame; plate: found inside the vehicle crop.
std::unique_ptr<Rig> make_rig(bool vehicle_present = true, std::size_t vehicle_class = 1,
                              std::array<float, 4> box = {100, 100, 300, 250}, float drift = 4.0F) {
  auto rig = std::make_unique<Rig>();
  Rig* r = rig.get();
  auto vehicles = fake_detector([r, vehicle_present, vehicle_class, box, drift] {
    if (!vehicle_present) return Found{};
    const auto dx = drift * static_cast<float>(r->frame_no);
    return Found{{box[0] + dx, box[1], box[2] + dx, box[3]}, vehicle_class, 0.9F};
  });
  auto plates =
      fake_detector([] { return Found{{60, 120, 130, 150}, 16, 0.9F}; }, rig->plate_probe);
  int counter = 0;
  rig->pipeline = std::make_unique<pipeline::AlprPipeline>(
      default_config(), std::move(vehicles), std::move(plates),
      fake_ocr("KA01AB1234", 0.9F, rig->dict),
      [counter]() mutable {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(++counter));
        return std::string(buf);
      },
      [r] { return r->now; });
  return rig;
}

pipeline::FrameResult step(Rig& rig, const std::string& camera, double now) {
  rig.now = now;
  const pipeline::FrameResult out =
      rig.pipeline->process(camera, cv::Mat(400, 640, CV_8UC3, cv::Scalar(30, 30, 30)));
  ++rig.frame_no;
  return out;
}

}  // namespace

TEST(AlprPipelineFake, TracksOneVehicleLocksItsPlateAndPublishesWhenMature) {
  auto rig = make_rig();
  std::string stable_id;
  bool published_at_maturity = false;
  std::optional<std::string> plate_after_three;

  const double times[] = {0.0, 0.5, 1.0, 1.6, 2.0};
  for (int i = 0; i < 5; ++i) {
    const auto out = step(*rig, "cam1", times[i]);
    ASSERT_EQ(out.detections.size(), 1U) << "frame " << i;
    EXPECT_EQ(out.detections[0].class_name, "car");
    if (i == 0) {
      stable_id = out.detections[0].stable_vehicle_id;
      EXPECT_EQ(stable_id, "cam1_00000001");
    }
    EXPECT_EQ(out.detections[0].stable_vehicle_id, stable_id) << "id must persist across frames";
    if (i < 2) {
      EXPECT_FALSE(out.publish) << "young track without a plate must not publish (frame " << i
                                << ")";
    }
    if (i == 2) {
      plate_after_three = out.detections[0].license_plate;
      EXPECT_TRUE(out.publish) << "plate just locked: publishes even though the track is young";
    }
    if (i == 3) published_at_maturity = out.publish;
    if (i == 4) {
      EXPECT_FALSE(out.publish) << "no repeat without a heartbeat";
    }
  }
  EXPECT_TRUE(published_at_maturity) << "1.5 s maturity passed at t=1.6";
  ASSERT_TRUE(plate_after_three.has_value()) << "3 reads x 0.9 >= lock score 2.0";
  EXPECT_EQ(*plate_after_three, "KA01AB1234");
  EXPECT_EQ(rig->pipeline->tracker_cameras(), (std::vector<std::string>{"cam1"}));
  EXPECT_EQ(rig->pipeline->vehicles().size(), 1U);
}

TEST(AlprPipelineFake, IgnoresNonVehicleClasses) {
  auto rig = make_rig(true, /*vehicle_class=*/0);  // class 0 = person
  const auto out = step(*rig, "cam1", 0.0);
  EXPECT_TRUE(out.detections.empty());
  EXPECT_FALSE(out.publish);
  EXPECT_TRUE(rig->pipeline->vehicles().empty());
}

TEST(AlprPipelineFake, EmptyFramesProduceNothing) {
  auto rig = make_rig(/*vehicle_present=*/false);
  const auto out = step(*rig, "cam1", 0.0);
  EXPECT_TRUE(out.detections.empty());
  EXPECT_TRUE(rig->pipeline->tracker_cameras().empty());
}

TEST(AlprPipelineFake, ExpiresVehiclesAndTrackersAfterTheGracePeriod) {
  auto rig = make_rig();
  (void)step(*rig, "cam1", 0.0);
  ASSERT_EQ(rig->pipeline->vehicles().size(), 1U);

  // 11 s later (> track_grace_sec = 10) the old vehicle is gone, so cam1's tracker is dropped and
  // restarted; the car in view becomes a brand-new vehicle with a new id.
  const auto out = step(*rig, "cam1", 11.0);
  ASSERT_EQ(out.detections.size(), 1U);
  EXPECT_EQ(out.detections[0].stable_vehicle_id, "cam1_00000002");
  EXPECT_EQ(rig->pipeline->vehicles().size(), 1U);
}

TEST(AlprPipelineFake, CamerasKeepSeparateTrackersAndUniqueIds) {
  auto rig = make_rig();
  const auto a = step(*rig, "camA", 0.0);
  const auto b = step(*rig, "camB", 0.1);
  ASSERT_EQ(a.detections.size(), 1U);
  ASSERT_EQ(b.detections.size(), 1U);
  EXPECT_NE(a.detections[0].stable_vehicle_id, b.detections[0].stable_vehicle_id);
  EXPECT_NE(a.detections[0].track_id, b.detections[0].track_id)
      << "track ids are shared across cameras";
  EXPECT_EQ(rig->pipeline->tracker_cameras(), (std::vector<std::string>{"camA", "camB"}));
}

TEST(AlprPipelineFake, EmptyFrameImageIsRejectedGracefully) {
  auto rig = make_rig();
  EXPECT_TRUE(rig->pipeline->process("cam1", cv::Mat()).detections.empty());
}

TEST(EventJson, MatchesTheWorkerSchema) {
  events::DetectionEvent e;
  e.event_id = "ev-1";
  e.camera_id = "cam1";
  e.timestamp = 12.5;
  e.frame_data = "QUJD";
  e.situations = {"car"};
  events::VehicleDetection d;
  d.class_name = "car";
  d.confidence = 0.75;
  d.bbox = {10, 20, 30, 40};
  d.track_id = 7;
  d.stable_vehicle_id = "cam1_00000001";
  d.license_plate = "KA01AB1234";
  d.first_seen = 3.5;
  e.detections.push_back(d);

  const std::string text = events::to_json(e);
  const auto j = nlohmann::json::parse(text);
  EXPECT_EQ(j["event_id"], "ev-1");
  EXPECT_EQ(j["is_alert"], true);
  EXPECT_EQ(j["frame_path"], "");
  EXPECT_EQ(j["frame_data"], "QUJD");
  ASSERT_EQ(j["detections"].size(), 1U);
  EXPECT_EQ(j["detections"][0]["bbox"]["w"], 30);
  EXPECT_EQ(j["detections"][0]["license_plate"], "KA01AB1234");
  EXPECT_DOUBLE_EQ(j["detections"][0]["first_seen"].get<double>(), 3.5);
  // Same field order as the Python dict, which keeps diffs against old events readable.
  EXPECT_LT(text.find("\"class_name\""), text.find("\"stable_vehicle_id\""));

  e.detections[0].license_plate.reset();
  EXPECT_EQ(nlohmann::json::parse(events::to_json(e))["detections"][0].count("license_plate"), 0U);
}

TEST(AlprPipelineFake, TallVehiclesFillingTheFrameLoseTheirTopHalfBeforePlateSearch) {
  // A bus covering the whole 640x400 frame: the plate detector must only see the lower half
  // (crop 640 x 200 -> scale_factor = [640/200, 640/640]). A car of the same size is not sliced.
  auto bus = make_rig(true, /*bus=*/4, {20, 20, 620, 380}, /*drift=*/0.0F);
  (void)step(*bus, "cam1", 0.0);
  ASSERT_EQ(bus->plate_probe->calls, 1);
  EXPECT_NEAR(bus->plate_probe->last_inputs[1].tensor.data[0], 640.0F / 200.0F, 1e-4);
  EXPECT_NEAR(bus->plate_probe->last_inputs[1].tensor.data[1], 640.0F / 640.0F, 1e-4);

  auto car = make_rig(true, /*car=*/1, {20, 20, 620, 380}, 0.0F);
  (void)step(*car, "cam1", 0.0);
  ASSERT_EQ(car->plate_probe->calls, 1);
  EXPECT_NEAR(car->plate_probe->last_inputs[1].tensor.data[0], 640.0F / 400.0F, 1e-4);
}

namespace {

// Pipeline whose vehicle detector returns the given boxes (box, class, score) on every frame.
std::unique_ptr<pipeline::AlprPipeline> pipeline_with_boxes(std::vector<std::array<float, 4>> boxes,
                                                            std::vector<std::size_t> classes,
                                                            std::vector<float> scores,
                                                            const std::filesystem::path& dict) {
  const std::size_t n = boxes.size();
  std::vector<float> flat;
  for (const auto& b : boxes) flat.insert(flat.end(), b.begin(), b.end());
  std::vector<float> class_scores(kClasses * n, 0.0F);
  for (std::size_t i = 0; i < n; ++i) class_scores[classes[i] * n + i] = scores[i];
  auto probe = std::make_shared<Probe>();
  auto vehicles = std::make_unique<infer::DetectorEngine>(
      std::make_unique<FakeModel>(probe,
                                  [=] {
                                    return std::vector<infer::Tensor>{
                                        make_tensor({1, n, 4}, flat),
                                        make_tensor({1, kClasses, n}, class_scores)};
                                  }),
      640);
  auto plates = fake_detector([] { return Found{}; });  // never finds a plate
  int counter = 0;
  return std::make_unique<pipeline::AlprPipeline>(
      default_config(), std::move(vehicles), std::move(plates), fake_ocr("KA01AB1234", 0.9F, dict),
      [counter]() mutable { return std::to_string(++counter); }, [] { return 0.0; });
}

}  // namespace

TEST(AlprPipelineFake, ClassAgnosticNmsKeepsOnlyTheStrongerOfTwoOverlappingVehicles) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict2.txt";
  // Same object reported as a car (0.9) and as an SUV (0.8): the model's per-class NMS keeps both,
  // the pipeline's class-agnostic NMS (IoU 0.3) must drop the SUV.
  auto pipe = pipeline_with_boxes({{{100, 100, 300, 250}}, {{105, 102, 305, 252}}}, {1, 2},
                                  {0.9F, 0.8F}, dict);
  const auto out = pipe->process("cam1", cv::Mat(400, 640, CV_8UC3));
  ASSERT_EQ(out.detections.size(), 1U);
  EXPECT_EQ(out.detections[0].class_name, "car");
  EXPECT_NEAR(out.detections[0].confidence, 0.9, 1e-6);
}

TEST(AlprPipelineFake, SeparateVehiclesAreAllKept) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict3.txt";
  auto pipe = pipeline_with_boxes({{{20, 20, 200, 150}}, {{400, 200, 600, 380}}}, {1, 4},
                                  {0.9F, 0.8F}, dict);
  EXPECT_EQ(pipe->process("cam1", cv::Mat(400, 640, CV_8UC3)).detections.size(), 2U);
}

TEST(AlprPipelineFake, BoxesBelowTheSizeGateAreDropped) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict4.txt";
  // 19 px wide (< min_box_w 20) and 19 px high.
  auto pipe = pipeline_with_boxes({{{100, 100, 119, 200}}, {{300, 100, 400, 119}}}, {1, 1},
                                  {0.9F, 0.9F}, dict);
  EXPECT_TRUE(pipe->process("cam1", cv::Mat(400, 640, CV_8UC3)).detections.empty());
}

// The [STATS] line's `in` / `proc` rates come from these two counters; the edge service has no
// other place that counts frames as they reach the AI.
TEST(AlprPipelineFake, CountsEveryFrameItReceivesAndProcesses) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict_counts.txt";
  auto pipe = pipeline_with_boxes({{{100, 100, 300, 300}}}, {1}, {0.9F}, dict);
  for (int i = 0; i < 3; ++i) (void)pipe->process("cam1", cv::Mat(400, 640, CV_8UC3));
  EXPECT_EQ(pipe->stats()->counter("frames_in"), 3);
  EXPECT_EQ(pipe->stats()->counter("frames_proc"), 3);
}

namespace {

struct ScriptedBox {
  std::array<float, 4> box;
  std::size_t cls{1};
  float score{0.9F};
};

// Pipeline whose vehicle detector returns, on each frame, whatever `next()` lists; time from `now`.
std::unique_ptr<pipeline::AlprPipeline> scripted_pipeline(
    std::function<std::vector<ScriptedBox>()> next, std::function<double()> now,
    const std::filesystem::path& dict) {
  auto probe = std::make_shared<Probe>();
  auto vehicles = std::make_unique<infer::DetectorEngine>(
      std::make_unique<FakeModel>(probe,
                                  [next = std::move(next)] {
                                    const std::vector<ScriptedBox> boxes = next();
                                    const std::size_t n = std::max<std::size_t>(boxes.size(), 1);
                                    std::vector<float> flat(4 * n, 0.0F);
                                    std::vector<float> scores(kClasses * n, 0.0F);
                                    for (std::size_t i = 0; i < boxes.size(); ++i) {
                                      std::copy(boxes[i].box.begin(), boxes[i].box.end(),
                                                flat.begin() + static_cast<long>(4 * i));
                                      scores[boxes[i].cls * n + i] = boxes[i].score;
                                    }
                                    return std::vector<infer::Tensor>{
                                        make_tensor({1, n, 4}, flat),
                                        make_tensor({1, kClasses, n}, scores)};
                                  }),
      640);
  auto plates = fake_detector([] { return Found{}; });  // never finds a plate
  int counter = 0;
  return std::make_unique<pipeline::AlprPipeline>(
      default_config(), std::move(vehicles), std::move(plates), fake_ocr("KA01AB1234", 0.9F, dict),
      [counter]() mutable { return std::to_string(++counter); }, std::move(now));
}

}  // namespace

// A car half hidden by a barrier drops below CONF_VEHICLE (0.5 by default) for a few frames: the
// weaker boxes (>= CONF_VEHICLE_TRACK) must keep its track and stable id instead of losing it.
TEST(AlprPipelineFake, LowConfidenceBoxesKeepAnExistingTrackAlive) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict_low.txt";
  const float scores[] = {0.9F, 0.9F, 0.35F, 0.35F, 0.9F};
  int frame = 0;
  double now = 0.0;
  auto pipe = scripted_pipeline(
      [&] {
        const float dx = 4.0F * static_cast<float>(frame);
        return std::vector<ScriptedBox>{{{100 + dx, 100, 300 + dx, 250}, 1, scores[frame]}};
      },
      [&] { return now; }, dict);
  std::string stable_id;
  int track_id = -1;
  for (frame = 0; frame < 5; ++frame) {
    now = 0.2 * frame;
    const auto out = pipe->process("cam1", cv::Mat(400, 640, CV_8UC3));
    ASSERT_EQ(out.detections.size(), 1U) << "the car is still tracked at frame " << frame;
    if (frame == 0) {
      stable_id = out.detections[0].stable_vehicle_id;
      track_id = out.detections[0].track_id;
    }
    EXPECT_EQ(out.detections[0].stable_vehicle_id, stable_id) << "frame " << frame;
    EXPECT_EQ(out.detections[0].track_id, track_id) << "no new track id at frame " << frame;
  }
}

TEST(AlprPipelineFake, ALowConfidenceBoxAloneDoesNotStartATrack) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict_low2.txt";
  auto pipe =
      scripted_pipeline([] { return std::vector<ScriptedBox>{{{100, 100, 300, 250}, 1, 0.35F}}; },
                        [] { return 0.0; }, dict);
  EXPECT_TRUE(pipe->process("cam1", cv::Mat(400, 640, CV_8UC3)).detections.empty());
}

// When a mature car triggers an event, a short-lived box (shadow, noise) tracked for only a moment
// must not ride along: it would become a zero-length "ghost" session and snapshot downstream.
// ByteTrack confirms a new box on its second frame, so the newcomer shows up at t=1.6 with an age
// of 0 s, exactly when the car matures and publishes.
TEST(AlprPipelineFake, PublishedEventsCarryOnlyMatureVehicles) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_pipeline_dict_mature.txt";
  double now = 0.0;
  auto pipe = scripted_pipeline(
      [&] {
        std::vector<ScriptedBox> boxes{{{100, 100, 300, 250}, 1, 0.9F}};  // the real car
        if (now >= 1.0) {
          boxes.push_back({{400, 200, 600, 380}, 4, 0.9F});  // short-lived newcomer
        }
        return boxes;
      },
      [&] { return now; }, dict);
  pipeline::FrameResult out;
  for (const double t : {0.0, 0.5, 1.0, 1.6}) {
    now = t;
    out = pipe->process("cam1", cv::Mat(400, 640, CV_8UC3));
  }
  ASSERT_TRUE(out.publish) << "the car matured (1.5 s) at t=1.6";
  ASSERT_EQ(out.detections.size(), 1U) << "the one-frame newcomer is not part of the event";
  EXPECT_EQ(out.detections[0].class_name, "car");
  EXPECT_EQ(out.situations, (std::vector<std::string>{"car"}));
}
