// The pipeline's parts on their own, built on trivial fakes of the interfaces (IObjectDetector,
// ITextRecognizer): no model files, no OpenVINO. This is what the interfaces buy.

#include <gtest/gtest.h>

#include <opencv2/core.hpp>

#include "GoldenConfig.h"
#include "infer/BackendRegistry.h"
#include "interfaces/IObjectDetector.h"
#include "interfaces/ITextRecognizer.h"
#include "pipeline/PlateReader.h"
#include "pipeline/VehicleTracker.h"

using namespace sentinel;

namespace {

class FakeDetector final : public infer::IObjectDetector {
 public:
  std::vector<infer::RawBox> boxes;
  int calls{0};
  std::vector<infer::RawBox> predict(const cv::Mat&, double) override {
    ++calls;
    return boxes;
  }
};

class FakeRecognizer final : public infer::ITextRecognizer {
 public:
  infer::OcrResult result{"KA01AB1234", 0.9};
  bool fail{false};
  int calls{0};
  infer::OcrResult recognize(const cv::Mat&) override {
    ++calls;
    if (fail) throw infer::InferenceError("NPU timeout");
    return result;
  }
};

struct Rig {
  explicit Rig(const nlohmann::json& overrides = nlohmann::json::object())
      : config(sentinel::testing::golden_config(overrides)),
        stats(std::make_shared<pipeline::PipelineStats>(0.0)) {
    auto detector = std::make_unique<FakeDetector>();
    auto recognizer = std::make_unique<FakeRecognizer>();
    plates = detector.get();
    ocr = recognizer.get();
    // One plate (100x40, aspect 2.5) inside the vehicle crop.
    plates->boxes = {{100, 250, 200, 290, 0.9, 16}};
    reader = std::make_unique<pipeline::PlateReader>(config, std::move(detector),
                                                     std::move(recognizer), stats);
    state.stable_id = "cam_1";
    state.camera_id = "cam";
    state.track_id = 7;
    state.final_category = "car";
    state.frames_seen = 1;
  }

  core::AppConfig config;
  std::shared_ptr<pipeline::PipelineStats> stats;
  FakeDetector* plates{nullptr};
  FakeRecognizer* ocr{nullptr};
  std::unique_ptr<pipeline::PlateReader> reader;
  alpr::VehicleState state;
  cv::Mat frame{480, 640, CV_8UC3, cv::Scalar(90, 90, 90)};
  alpr::IntBox vehicle{100, 100, 400, 400};
};

}  // namespace

TEST(PlateReader, ReadsAndLocksAPlateAndCountsTheOcrRead) {
  Rig rig({{"plate_lock_score", 0.5}});
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 1);
  EXPECT_EQ(rig.state.ocr_reads, 1);
  EXPECT_EQ(rig.state.last_ocr_frame, 1);
  ASSERT_TRUE(rig.state.plates.locked());
  EXPECT_EQ(*rig.state.plates.locked(), "KA01AB1234");
}

TEST(PlateReader, CorrectsConfusableCharactersBeforeVoting) {
  Rig rig({{"plate_lock_score", 0.5}});
  rig.ocr->result = {"KAO1ABI234", 0.9};  // O for 0, I for 1
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  ASSERT_TRUE(rig.state.plates.locked());
  EXPECT_EQ(*rig.state.plates.locked(), "KA01AB1234");
}

TEST(PlateReader, NoPlateFoundMeansNoOcrAndNoBudgetSpent) {
  Rig rig;
  rig.plates->boxes.clear();
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 0);
  EXPECT_EQ(rig.state.ocr_reads, 0);
}

TEST(PlateReader, ASmallCropIsSkippedWithoutSpendingTheOcrSlot) {
  Rig rig({{"ocr_min_crop_w", 10000}});
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 0);
  EXPECT_EQ(rig.state.ocr_reads, 0);
  EXPECT_EQ(rig.stats->counter("skip_small"), 1);
}

TEST(PlateReader, ABlurryCropIsSkipped) {
  Rig rig({{"ocr_min_sharpness", 1.0e9}});  // a flat grey frame has a Laplacian variance of 0
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 0);
  EXPECT_EQ(rig.stats->counter("skip_blur"), 1);
}

TEST(PlateReader, AFailingRecognizerIsCountedAndNeverThrown) {
  Rig rig({{"plate_lock_score", 0.5}});
  rig.ocr->fail = true;
  EXPECT_NO_THROW(rig.reader->read(rig.frame, rig.vehicle, rig.state));
  EXPECT_EQ(rig.reader->ocr_failures(), 1U);
  EXPECT_FALSE(rig.state.plates.locked());
  EXPECT_EQ(rig.state.ocr_reads, 1) << "the attempt was made";
}

TEST(PlateReader, TextThatIsNotAPlateAddsNoVote) {
  Rig rig({{"plate_lock_score", 0.1}});
  rig.ocr->result = {"HELLO", 0.95};
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_FALSE(rig.state.plates.locked());
  EXPECT_TRUE(rig.state.plates.candidates().empty());
}

TEST(PlateReader, RefusesMissingDependencies) {
  const core::AppConfig config = sentinel::testing::golden_config(nlohmann::json::object());
  EXPECT_THROW(pipeline::PlateReader(config, nullptr, std::make_unique<FakeRecognizer>(),
                                     std::make_shared<pipeline::PipelineStats>(0.0)),
               infer::InferenceError);
}

TEST(VehicleTracker, KeepsVehiclesDropsOtherClassesAndTinyBoxes) {
  const core::AppConfig config = sentinel::testing::golden_config(nlohmann::json::object());
  pipeline::VehicleTracker tracker(config, std::make_shared<pipeline::PipelineStats>(0.0));
  const std::vector<infer::RawBox> raw = {
      {100, 100, 260, 200, 0.9, 1},   // car
      {400, 100, 410, 110, 0.9, 1},   // 10 x 10: below MIN_BOX
      {300, 300, 380, 360, 0.9, 16},  // a number plate class, not a vehicle
  };
  const auto tracked = tracker.track("camA", raw);
  ASSERT_EQ(tracked.size(), 1U);
  EXPECT_EQ(tracked[0].detection.class_id, 1);
  EXPECT_EQ(tracker.cameras(), (std::vector<std::string>{"camA"}));
}

TEST(VehicleTracker, NothingToTrackLeavesTheTrackerUntouched) {
  const core::AppConfig config = sentinel::testing::golden_config(nlohmann::json::object());
  pipeline::VehicleTracker tracker(config, std::make_shared<pipeline::PipelineStats>(0.0));
  EXPECT_TRUE(tracker.track("camA", {}).empty());
  EXPECT_TRUE(tracker.track("camA", {{300, 300, 380, 360, 0.9, 16}}).empty());
  EXPECT_TRUE(tracker.cameras().empty());
}

TEST(VehicleTracker, ForgetsCamerasThatAreNoLongerActive) {
  const core::AppConfig config = sentinel::testing::golden_config(nlohmann::json::object());
  pipeline::VehicleTracker tracker(config, std::make_shared<pipeline::PipelineStats>(0.0));
  const std::vector<infer::RawBox> raw = {{100, 100, 260, 200, 0.9, 1}};
  (void)tracker.track("camB", raw);
  (void)tracker.track("camA", raw);
  EXPECT_EQ(tracker.cameras(), (std::vector<std::string>{"camA", "camB"}));
  tracker.forget_inactive([](const std::string& cam) { return cam == "camA"; });
  EXPECT_EQ(tracker.cameras(), (std::vector<std::string>{"camA"}));
}
