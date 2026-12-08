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
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "AlprPipeline.h"
#include "DetectorEngine.h"
#include "EventJson.h"
#include "FakeModel.h"
#include "LogCapture.h"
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

// A vehicle whose score sags below CONF_VEHICLE for a while (glare, a barrier crossing it).
std::vector<pipeline::FrameResult> run_sagging_vehicle(bool low_score_floor) {
  struct State {
    int frame{0};
    double now{0.0};
  };
  auto st = std::make_shared<State>();
  auto vehicles = fake_detector([st] {
    const float score = st->frame < 5 ? 0.9F : 0.3F;
    return Found{{100, 100, 300, 250}, 1, score};
  });
  auto plates = fake_detector([] { return Found{}; });
  const core::AppConfig cfg =
      core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "TRACK_DETECTOR_CONF" && low_score_floor) return std::string("0.2");
        return std::nullopt;
      });
  int counter = 0;
  pipeline::AlprPipeline pipeline(
      cfg, std::move(vehicles), std::move(plates),
      fake_ocr("KA01AB1234", 0.9F, std::filesystem::temp_directory_path() / "sentinel_floor.txt"),
      [counter]() mutable { return std::to_string(++counter); }, [st] { return st->now; });
  std::vector<pipeline::FrameResult> out;
  for (; st->frame < 10; ++st->frame) {
    st->now = 0.2 * st->frame;
    out.push_back(pipeline.process("cam", cv::Mat(400, 640, CV_8UC3, cv::Scalar(30, 30, 30))));
  }
  return out;
}

// One parked car seen for a second, then no frames at all for `silence` seconds (the motion gate
// closed), then seen again. Returns the stable id of the car before and after.
std::pair<std::string, std::string> park_and_resume(double credit, double silence) {
  auto now = std::make_shared<double>(0.0);
  auto vehicles = fake_detector([] { return Found{{100, 100, 300, 250}, 1, 0.9F}; });
  auto plates = fake_detector([] { return Found{}; });
  const core::AppConfig cfg =
      core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "TRACK_PAUSE_CREDIT_SEC") return std::to_string(credit);
        return std::nullopt;
      });
  int counter = 0;
  pipeline::AlprPipeline pipeline(
      cfg, std::move(vehicles), std::move(plates),
      fake_ocr("KA01AB1234", 0.9F, std::filesystem::temp_directory_path() / "sentinel_pause.txt"),
      [counter]() mutable { return std::to_string(++counter); }, [now] { return *now; });
  const cv::Mat frame(400, 640, CV_8UC3, cv::Scalar(30, 30, 30));
  std::string before;
  for (int i = 0; i < 5; ++i) {
    *now = 0.2 * i;
    before = pipeline.process("gate", frame).detections.at(0).stable_vehicle_id;
  }
  *now += silence;
  return {before, pipeline.process("gate", frame).detections.at(0).stable_vehicle_id};
}

// A plate-less vehicle that drifts `drift` px per frame for 15 frames, 0.2 s apart. Returns whether
// any frame was published and whether the last frame still lists the vehicle as a mature detection.
std::pair<bool, bool> run_plateless(float drift, const char* min_travel) {
  struct State {
    int frame{0};
    double now{0.0};
  };
  auto st = std::make_shared<State>();
  auto vehicles = fake_detector([st, drift] {
    const float dx = drift * static_cast<float>(st->frame);
    return Found{{100 + dx, 100, 300 + dx, 250}, 1, 0.9F};
  });
  auto plates = fake_detector([] { return Found{}; });
  const core::AppConfig cfg =
      core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "EVENT_MIN_TRAVEL") return std::string(min_travel);
        return std::nullopt;
      });
  int counter = 0;
  pipeline::AlprPipeline pipeline(
      cfg, std::move(vehicles), std::move(plates),
      fake_ocr("KA01AB1234", 0.9F, std::filesystem::temp_directory_path() / "sentinel_travel.txt"),
      [counter]() mutable { return std::to_string(++counter); }, [st] { return st->now; });
  bool published = false;
  pipeline::FrameResult last;
  for (; st->frame < 15; ++st->frame) {
    st->now = 0.2 * st->frame;
    last = pipeline.process("gate", cv::Mat(400, 640, CV_8UC3, cv::Scalar(30, 30, 30)));
    published = published || last.publish;
  }
  return {published, !last.detections.empty() && last.detections[0].mature};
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

TEST(AlprPipelineFake, LowScoreBoxesKeepATrackAliveOnlyWhenTheTrackerFloorIsLowered) {
  const auto without = run_sagging_vehicle(false);
  const auto with = run_sagging_vehicle(true);
  ASSERT_EQ(without.size(), 10U);
  ASSERT_EQ(with.size(), 10U);
  ASSERT_EQ(with[0].detections.size(), 1U);
  const int born_as = with[0].detections[0].track_id;
  for (std::size_t i = 5; i < 10; ++i) {
    EXPECT_TRUE(without[i].detections.empty()) << "frame " << i;  // under CONF_VEHICLE: invisible
    ASSERT_EQ(with[i].detections.size(), 1U) << "frame " << i;  // kept alive by the low-score pass
    EXPECT_EQ(with[i].detections[0].track_id, born_as);
  }
}

TEST(AlprPipelineFake, AVehicleWaitingWhileTheCameraIsQuietKeepsItsIdentity) {
  const auto kept = park_and_resume(/*credit=*/60.0, /*silence=*/30.0);
  EXPECT_EQ(kept.first, kept.second);
  const auto lost = park_and_resume(/*credit=*/0.0, /*silence=*/30.0);  // the old behaviour
  EXPECT_NE(lost.first, lost.second);
}

TEST(AlprPipelineFake, ThePauseCreditIsCappedSoALongAbsenceStillExpiresTheVehicle) {
  const auto gone = park_and_resume(/*credit=*/20.0, /*silence=*/600.0);
  EXPECT_NE(gone.first, gone.second);
}

TEST(AlprPipelineFake, APlatelessVehicleThatNeverMovesIsNotReportedWhenATravelIsRequired) {
  EXPECT_EQ(run_plateless(0.0F, "0.05"), (std::pair<bool, bool>{false, false}));
  EXPECT_EQ(run_plateless(0.0F, "0"), (std::pair<bool, bool>{true, true}));  // off: as before
}

TEST(AlprPipelineFake, APlatelessVehicleThatMovesIsReportedOnceItHasTravelled) {
  EXPECT_EQ(run_plateless(20.0F, "0.05"), (std::pair<bool, bool>{true, true}));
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

// The plate and how far its vote has got are visible at INFO without per-frame noise: one line when
// the vote starts, one at the lock, one summary when the vehicle is forgotten; every detection
// carries the status for the event log line.
TEST(AlprPipelineFake, LogsThePlateAndItsLockStatusAtEveryChange) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  auto rig = make_rig();  // OCR reads KA01AB1234 at 0.9 per frame; a lock needs a score of 2.0

  const auto first = step(*rig, "cam1", 0.0);
  ASSERT_EQ(first.detections.size(), 1U);
  EXPECT_EQ(first.detections[0].plate_status, "voting");
  (void)step(*rig, "cam1", 0.5);  // same leader, still voting: no new line
  const auto locked = step(*rig, "cam1", 1.0);
  EXPECT_EQ(locked.detections[0].plate_status, "locked");

  const auto status = cap.with_msg("plate status");
  ASSERT_EQ(status.size(), 1U) << "only the start of the vote, not every read";
  EXPECT_EQ(status[0]["vehicle"], "cam1_00000001");
  EXPECT_EQ(status[0]["class"], "car");
  EXPECT_EQ(status[0]["plate"], "KA01AB1234");
  EXPECT_EQ(status[0]["plate_status"], "voting");
  EXPECT_EQ(status[0]["score"], "0.90/2.00");
  EXPECT_EQ(status[0]["votes"], "1/1");
  EXPECT_EQ(status[0]["reads"], "1");

  const auto lock = cap.with_msg("plate locked");
  ASSERT_EQ(lock.size(), 1U);
  EXPECT_EQ(lock[0]["plate"], "KA01AB1234");
  EXPECT_EQ(lock[0]["plate_status"], "locked");
  EXPECT_EQ(lock[0]["score"], "2.70/2.00");
  EXPECT_EQ(lock[0]["reads"], "3");

  (void)step(*rig, "cam1", 30.0);  // 29 s unseen: the car is forgotten (a new one takes its place)
  const auto left = cap.with_msg("vehicle left");
  ASSERT_EQ(left.size(), 1U);
  EXPECT_EQ(left[0]["vehicle"], "cam1_00000001");
  EXPECT_EQ(left[0]["plate"], "KA01AB1234");
  EXPECT_EQ(left[0]["plate_status"], "locked");
  EXPECT_EQ(left[0]["seconds"], "1.00");
  EXPECT_EQ(left[0]["frames"], "3");
  EXPECT_EQ(left[0]["published"], "yes");
}

// A vehicle whose plate is never read leaves with plate "-" and status none.
TEST(AlprPipelineFake, AVehicleWithoutAPlateLeavesWithStatusNone) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  double now = 0.0;
  auto pipe = scripted_pipeline([] { return std::vector<ScriptedBox>{{{100, 100, 300, 250}}}; },
                                [&] { return now; },
                                std::filesystem::temp_directory_path() / "sentinel_left_dict.txt");
  (void)pipe->process("cam1", cv::Mat(400, 640, CV_8UC3));
  now = 20.0;
  (void)pipe->process("cam1", cv::Mat(400, 640, CV_8UC3));
  const auto left = cap.with_msg("vehicle left");
  ASSERT_EQ(left.size(), 1U);
  EXPECT_EQ(left[0]["plate"], "-");
  EXPECT_EQ(left[0]["plate_status"], "none");
  EXPECT_FALSE(left[0].contains("score")) << "no vote, no score";
  EXPECT_EQ(left[0]["published"], "no");
  EXPECT_TRUE(cap.with_msg("plate status").empty());
}

namespace {

// One car standing still in a 640 x 400 frame at 2 fps for `seconds`; from `drive_off_at` (if >= 0)
// it drives away at 10 px per frame. The plate is visible (and reads KA01AB1234) or never found.
struct ParkedRun {
  int plate_calls_total{0};
  int plate_calls_while_parked{0};  // plate-detector runs on frames where the car is parked
  int events{0};
  std::set<std::string> vehicle_ids;
  std::string last_status;
};

ParkedRun run_parked_car(bool plate_visible, const char* parked_after, double seconds,
                         double drive_off_at = -1.0) {
  double now = 0.0;
  auto plate_probe = std::make_shared<Probe>();
  auto vehicles = fake_detector([&now, drive_off_at] {
    const float dx = drive_off_at >= 0.0 && now >= drive_off_at
                         ? 20.0F * static_cast<float>(now - drive_off_at)
                         : 0.0F;
    return Found{{100 + dx, 100, 300 + dx, 250}, 1, 0.9F};
  });
  auto plates = fake_detector(
      [plate_visible] { return plate_visible ? Found{{60, 120, 130, 150}, 16, 0.9F} : Found{}; },
      plate_probe);
  const core::AppConfig cfg =
      core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "PARKED_AFTER_SEC") return std::string(parked_after);
        if (name == "EVENT_HEARTBEAT_SECONDS") return std::string("3");
        if (name == "PARKED_HEARTBEAT_SECONDS") return std::string("25");
        return std::nullopt;
      });
  int counter = 0;
  pipeline::AlprPipeline pipe(
      cfg, std::move(vehicles), std::move(plates),
      fake_ocr("KA01AB1234", 0.9F, std::filesystem::temp_directory_path() / "sentinel_parked.txt"),
      [counter]() mutable { return std::to_string(++counter); }, [&now] { return now; });
  ParkedRun run;
  const cv::Mat frame(400, 640, CV_8UC3, cv::Scalar(30, 30, 30));
  const int frames = static_cast<int>(seconds * 2.0);
  for (int i = 0; i <= frames; ++i) {
    now = 0.5 * i;
    const int calls_before = plate_probe->calls;
    const auto out = pipe.process("gate", frame);
    const bool parked = !pipe.vehicles().empty() && pipe.vehicles().front().parking.parked;
    if (parked) run.plate_calls_while_parked += plate_probe->calls - calls_before;
    if (out.publish) ++run.events;
    for (const auto& d : out.detections) {
      run.vehicle_ids.insert(d.stable_vehicle_id);
      run.last_status = d.plate_status;
    }
  }
  run.plate_calls_total = plate_probe->calls;
  return run;
}

}  // namespace

// Bucket item: a parked car kept having its plate read on every frame and sent an event every 3 s,
// for as long as it stood there. Parked, a locked plate is not read again and the keep-alive comes
// every 25 s. 150 s are simulated (2 fps): long enough for parking, every attempt and five
// keep-alives, and short enough for the sanitizer builds.
TEST(AlprPipelineFake, AParkedCarWithALockedPlateIsNotReadAgainAndSendsOnlyKeepAlives) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  const ParkedRun before = run_parked_car(true, "0", 150.0);  // feature off: the old behaviour
  const ParkedRun after = run_parked_car(true, "20", 150.0);

  EXPECT_GE(before.plate_calls_total, 300) << "every frame read the plate again";
  EXPECT_GE(before.events, 40) << "an event every 3.5 s (the first frame after 3 s at 2 fps)";

  EXPECT_EQ(after.plate_calls_while_parked, 0);
  EXPECT_LE(after.plate_calls_total, 42) << "only the 20 s before it counted as parked";
  EXPECT_LE(after.events, 13) << "7 before parking, then one per 25 s";
  EXPECT_GE(after.events, 11) << "the keep-alive still holds the incident open";
  EXPECT_EQ(after.vehicle_ids.size(), 1U) << "one vehicle, one incident";
  EXPECT_EQ(after.last_status, "locked");
  const auto parked = cap.with_msg("vehicle parked");
  ASSERT_EQ(parked.size(), 1U);
  EXPECT_EQ(parked[0]["plate"], "KA01AB1234");
  EXPECT_EQ(parked[0]["plate_status"], "locked");
}

// A parked car whose plate is never found gets 6 tries 10 s apart, then stops (status gave_up).
TEST(AlprPipelineFake, AParkedCarWithoutAPlateGetsSixTriesThenGivesUp) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  const ParkedRun before = run_parked_car(false, "0", 150.0);
  const ParkedRun after = run_parked_car(false, "20", 150.0);

  EXPECT_GE(before.plate_calls_total, 300);
  EXPECT_EQ(after.plate_calls_while_parked, 6);
  EXPECT_EQ(after.last_status, "gave_up");
  EXPECT_EQ(cap.with_msg("plate reading stopped while parked").size(), 1U);
  ASSERT_EQ(cap.with_msg("vehicle parked").size(), 1U);
}

// When the parked car drives off, it is the same vehicle and its plate is tried normally again.
TEST(AlprPipelineFake, AParkedCarThatDrivesOffIsReadAgainAsTheSameVehicle) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  // Parked at 20 s, gave up at 70 s, drives off at 100 s.
  const ParkedRun run = run_parked_car(false, "20", 110.0, /*drive_off_at=*/100.0);
  EXPECT_EQ(run.vehicle_ids.size(), 1U);
  EXPECT_NE(run.last_status, "gave_up") << "moving again: a fresh attempt budget";
  EXPECT_GT(run.plate_calls_total, 6 + 40) << "every frame tries the plate again after it moves";
  const auto moving = cap.with_msg("vehicle moving again");
  ASSERT_EQ(moving.size(), 1U);
  EXPECT_EQ(moving[0]["vehicle"], "gate_1");
}

namespace {

// OCR fake that returns `reads` one after another (then the last one again), each decoded from a
// dictionary of 0-9A-Z at its confidence.
std::unique_ptr<infer::OcrEngine> sequence_ocr(std::vector<std::pair<std::string, float>> reads,
                                               const std::filesystem::path& dict_path) {
  {
    std::ofstream out(dict_path);
    for (char c = '0'; c <= '9'; ++c) out << c << "\n";
    for (char c = 'A'; c <= 'Z'; ++c) out << c << "\n";
  }
  const std::size_t classes = 1 + 36 + 1;
  std::vector<infer::Tensor> outputs;
  for (const auto& [text, conf] : reads) {
    std::vector<float> probs;
    std::size_t steps = 0;
    char previous = '\0';
    for (const char c : text) {
      if (c == previous) {  // CTC merges repeats: a real model emits a blank between "XX"
        std::vector<float> blank(classes, 0.0F);
        blank[0] = conf;
        probs.insert(probs.end(), blank.begin(), blank.end());
        ++steps;
      }
      std::vector<float> step(classes, 0.0F);
      const std::size_t idx = (c >= 'A') ? static_cast<std::size_t>(c - 'A') + 11
                                         : static_cast<std::size_t>(c - '0') + 1;
      step[idx] = conf;
      probs.insert(probs.end(), step.begin(), step.end());
      ++steps;
      previous = c;
    }
    outputs.push_back(make_tensor({1, steps, classes}, probs));
  }
  auto next = std::make_shared<std::size_t>(0);
  return std::make_unique<infer::OcrEngine>(
      std::make_unique<FakeModel>(std::make_shared<Probe>(),
                                  [outputs, next] {
                                    const infer::Tensor t =
                                        outputs[std::min(*next, outputs.size() - 1)];
                                    ++*next;
                                    return std::vector<infer::Tensor>{t};
                                  }),
      dict_path.string());
}

// The reported car: 9 sharp reads of AP39HX3636, none repeated exactly. Settings of .env.example
// (2 agreeing reads and a score of 0.8 to lock, state codes checked); `consensus` = minimum reads
// for a consensus lock ("0" = off). Returns the plate the car ended with.
std::optional<std::string> run_reported_car(const char* consensus) {
  double now = 0.0;
  int frame = 0;
  auto vehicles = fake_detector([&frame] {
    const auto dx = 4.0F * static_cast<float>(frame);
    return Found{{100 + dx, 100, 300 + dx, 250}, 1, 0.9F};
  });
  auto plates = fake_detector([] { return Found{{60, 120, 130, 150}, 16, 0.9F}; });
  const core::AppConfig cfg =
      core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "PLATE_LOCK_SCORE") return std::string("0.8");
        if (name == "PLATE_MIN_AGREEING_READS") return std::string("2");
        if (name == "PLATE_VALIDATE_STATE_CODE") return std::string("true");
        if (name == "PLATE_CONSENSUS_MIN_READS") return std::string(consensus);
        return std::nullopt;
      });
  int counter = 0;
  pipeline::AlprPipeline pipe(
      cfg, std::move(vehicles), std::move(plates),
      sequence_ocr({{"AP39X3636", 0.85F},
                    {"AP39XX3636", 0.82F},
                    {"CAP9HX3636", 0.70F},
                    {"APA9HK3636", 0.72F},
                    {"AP39HX3B36", 0.60F},
                    {"4P39HX3636", 0.58F},
                    {"AP3HX3636", 0.50F},
                    {"AP39H3636", 0.52F},
                    {"APS9HX363", 0.45F}},
                   std::filesystem::temp_directory_path() / "sentinel_consensus_dict.txt"),
      [counter]() mutable { return std::to_string(++counter); }, [&now] { return now; });
  std::optional<std::string> plate;
  for (; frame < 9; ++frame) {
    now = 0.2 * frame;
    const auto out = pipe.process("gate", cv::Mat(400, 640, CV_8UC3, cv::Scalar(30, 30, 30)));
    if (!out.detections.empty()) plate = out.detections[0].license_plate;
  }
  return plate;
}

}  // namespace

// Bug report: no read repeated exactly, so the exact vote never locked and the car left without a
// plate. With the consensus on, the plate closest to all nine reads locks.
TEST(AlprPipelineFake, AnUnrepeatedButConsistentPlateLocksByConsensus) {
  sentinel::testing::LogCapture cap;
  core::set_log_level(core::LogLevel::kInfo);
  EXPECT_EQ(run_reported_car("0"), std::nullopt) << "the reported bug: exact votes only";
  EXPECT_TRUE(cap.with_msg("plate locked by consensus").empty());

  EXPECT_EQ(run_reported_car("3"), std::optional<std::string>("AP39HX3636"));
  const auto lines = cap.with_msg("plate locked by consensus");
  ASSERT_EQ(lines.size(), 1U);
  EXPECT_EQ(lines[0]["plate"], "AP39HX3636");
  EXPECT_EQ(lines[0]["plate_status"], "locked");
  EXPECT_TRUE(cap.with_msg("plate locked").empty()) << "no exact lock happened";
}

namespace {

// A car crossing the frame at a constant size whose plate is never found, 100 frames at 5 fps.
// Returns how often the plate detector ran.
int plate_runs_for_crossing_car(const char* budget) {
  double now = 0.0;
  int frame = 0;
  auto plate_probe = std::make_shared<Probe>();
  auto vehicles = fake_detector([&frame] {
    const auto dx = 3.0F * static_cast<float>(frame);
    return Found{{20 + dx, 100, 220 + dx, 250}, 1, 0.9F};
  });
  auto plates = fake_detector([] { return Found{}; }, plate_probe);
  const core::AppConfig cfg =
      core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "PLATE_ATTEMPTS_BUDGET") return std::string(budget);
        return std::nullopt;
      });
  int counter = 0;
  pipeline::AlprPipeline pipe(
      cfg, std::move(vehicles), std::move(plates),
      fake_ocr("KA01AB1234", 0.9F, std::filesystem::temp_directory_path() / "sentinel_budget.txt"),
      [counter]() mutable { return std::to_string(++counter); }, [&now] { return now; });
  for (; frame < 100; ++frame) {
    now = 0.2 * frame;
    (void)pipe.process("gate", cv::Mat(400, 640, CV_8UC3, cv::Scalar(30, 30, 30)));
  }
  return plate_probe->calls;
}

}  // namespace

// Real footage: the plate detector used ~72% of a core because every unlocked vehicle ran it on
// every frame. With the budget a car whose plate is not found gets 10 runs, then one per second.
TEST(AlprPipelineFake, ThePlateDetectorBudgetSlowsDownUnreadablePlates) {
  EXPECT_EQ(plate_runs_for_crossing_car("0"), 100) << "the old behaviour: every frame";
  const int budgeted = plate_runs_for_crossing_car("10");
  EXPECT_GE(budgeted, 26);
  EXPECT_LE(budgeted, 30) << "10 + one per 5 frames for the other 90";
}
