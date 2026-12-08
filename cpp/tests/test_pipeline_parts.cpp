// The pipeline's parts on their own, built on trivial fakes of the interfaces (IObjectDetector,
// ITextRecognizer): no model files, no OpenVINO. This is what the interfaces buy.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <vector>

#include "BackendRegistry.h"
#include "GoldenConfig.h"
#include "IObjectDetector.h"
#include "ITextRecognizer.h"
#include "PlateReader.h"
#include "VehicleTracker.h"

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
  std::vector<infer::OcrResult> script;  // when set: returned in call order (then the last again)
  bool fail{false};
  int calls{0};
  cv::Size last_size;           // of the crop the OCR was last given
  std::vector<cv::Size> sizes;  // of every crop, in call order
  cv::Vec3b last_pixel;         // its first pixel
  infer::OcrResult recognize(const cv::Mat& crop) override {
    ++calls;
    last_size = crop.size();
    sizes.push_back(crop.size());
    last_pixel = crop.at<cv::Vec3b>(0, 0);
    if (fail) throw infer::InferenceError("NPU timeout");
    if (!script.empty()) {
      return script[std::min(static_cast<std::size_t>(calls - 1), script.size() - 1)];
    }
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

// The plate is located on the AI frame; the OCR gets the same region of the larger picture.
TEST(PlateReader, TheOcrCropComesFromTheDetailPictureWhenThereIsOne) {
  Rig rig;
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  const cv::Size from_frame = rig.ocr->last_size;
  EXPECT_EQ(rig.ocr->last_pixel, cv::Vec3b(90, 90, 90));
  ASSERT_GT(from_frame.width, 0);

  const cv::Mat detail(rig.frame.rows * 2, rig.frame.cols * 2, CV_8UC3, cv::Scalar(200, 200, 200));
  rig.state.last_ocr_frame = 0;
  rig.reader->read(rig.frame, rig.vehicle, rig.state, detail);
  EXPECT_EQ(rig.ocr->last_pixel, cv::Vec3b(200, 200, 200));
  EXPECT_NEAR(rig.ocr->last_size.width, from_frame.width * 2, 2);
  EXPECT_NEAR(rig.ocr->last_size.height, from_frame.height * 2, 2);
  EXPECT_EQ(rig.plates->calls, 2) << "the plate is found once per read, on the AI frame";
}

TEST(PlateReader, TheDetailCropFollowsThePlateNotJustTheSize) {
  Rig rig;
  cv::Mat detail(rig.frame.rows * 2, rig.frame.cols * 2, CV_8UC3, cv::Scalar(10, 10, 10));
  // The vehicle crop starts at (70,70) (10% padding); the plate box (100,250)-(200,290) in it, plus
  // 15% padding, spans (155,314)-(285,366) of the frame: paint exactly that, doubled, bright.
  cv::rectangle(detail, cv::Rect(2 * 155, 2 * 314, 2 * 130, 2 * 52), cv::Scalar(240, 240, 240),
                cv::FILLED);
  rig.reader->read(rig.frame, rig.vehicle, rig.state, detail);
  EXPECT_EQ(rig.ocr->last_pixel, cv::Vec3b(240, 240, 240))
      << "the crop starts on the plate, not on the background";
  EXPECT_EQ(rig.ocr->last_size, cv::Size(260, 104));
}

// The plate box (100 x 40) is padded sideways and up/down separately: the rows above and below a
// plate are bumper and grille, which the OCR reads into the text (measured: EHO5GAOST for
// MH05GA0511 with 15 % above and below, the right plate without).
TEST(PlateReader, ThePlateCropIsPaddedSidewaysAndVerticallyOnTheirOwn) {
  Rig reference;
  reference.reader->read(reference.frame, reference.vehicle, reference.state);
  EXPECT_EQ(reference.ocr->last_size, cv::Size(130, 52)) << "15 % each way by default";

  Rig one_value({{"plate_crop_padding", 0.05}});
  one_value.reader->read(one_value.frame, one_value.vehicle, one_value.state);
  EXPECT_EQ(one_value.ocr->last_size, cv::Size(110, 44)) << "one value pads both ways";

  Rig split({{"plate_crop_padding", 0.05}, {"plate_crop_padding_y", 0.0}});
  split.reader->read(split.frame, split.vehicle, split.state);
  EXPECT_EQ(split.ocr->last_size, cv::Size(110, 40)) << "no rows above or below the plate box";
}

// With OCR_GATE_CROP_PADDING the size gate judges the plate box padded 15 % every way (130 x 52),
// as it did before the OCR crop was tightened, and the OCR still gets the tight crop (110 x 40).
TEST(PlateReader, TheGateCropPaddingDecidesWhatTheGatesJudgeNotWhatTheOcrReads) {
  Rig tight({{"plate_crop_padding", 0.05}, {"plate_crop_padding_y", 0.0}, {"ocr_min_crop_w", 120}});
  tight.reader->read(tight.frame, tight.vehicle, tight.state);
  EXPECT_EQ(tight.ocr->calls, 0) << "the 110 px OCR crop is below the gate";

  Rig gated({{"plate_crop_padding", 0.05},
             {"plate_crop_padding_y", 0.0},
             {"ocr_min_crop_w", 120},
             {"ocr_gate_crop_padding", 0.15}});
  gated.reader->read(gated.frame, gated.vehicle, gated.state);
  EXPECT_EQ(gated.ocr->calls, 1) << "the 130 px gate crop passes";
  EXPECT_EQ(gated.ocr->last_size, cv::Size(110, 40)) << "the OCR still reads the tight crop";
}

TEST(PlateReader, ADetailPictureNotLargerThanTheFrameIsIgnored) {
  Rig rig;
  const cv::Mat same(rig.frame.size(), CV_8UC3, cv::Scalar(200, 200, 200));
  rig.reader->read(rig.frame, rig.vehicle, rig.state, same);
  EXPECT_EQ(rig.ocr->last_pixel, cv::Vec3b(90, 90, 90));
}

TEST(PlateReader, TheSizeGateJudgesTheDetailCrop) {
  // The plate is 130 x 52 px on the AI frame, 260 x 104 on the detail picture.
  Rig rig({{"ocr_min_crop_w", 200}});
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 0) << "too small on the AI frame";
  const cv::Mat detail(rig.frame.rows * 2, rig.frame.cols * 2, CV_8UC3, cv::Scalar(200, 200, 200));
  rig.reader->read(rig.frame, rig.vehicle, rig.state, detail);
  EXPECT_EQ(rig.ocr->calls, 1) << "large enough on the detail picture";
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

TEST(PlateSharpness, DoesNotDependOnHowManyPixelsThePlateHas) {
  cv::Mat plate(48, 150, CV_8UC3, cv::Scalar(230, 230, 230));
  cv::putText(plate, "KA01AB1234", cv::Point(4, 34), cv::FONT_HERSHEY_SIMPLEX, 1.0,
              cv::Scalar(20, 20, 20), 2);
  cv::Mat twice;
  cv::resize(plate, twice, cv::Size(), 2.0, 2.0, cv::INTER_NEAREST);
  cv::Mat half;
  cv::resize(plate, half, cv::Size(), 0.5, 0.5, cv::INTER_AREA);

  const double base = pipeline::plate_sharpness(plate);
  ASSERT_GT(base, 100.0);
  EXPECT_NEAR(pipeline::plate_sharpness(twice), base, 0.15 * base)
      << "same plate, twice the pixels";
  EXPECT_LT(pipeline::plate_sharpness(half), base) << "half the pixels carry less detail";
}

TEST(PlateSharpness, ABlurredPlateScoresFarLower) {
  cv::Mat plate(96, 300, CV_8UC3, cv::Scalar(230, 230, 230));
  cv::putText(plate, "KA01AB1234", cv::Point(8, 68), cv::FONT_HERSHEY_SIMPLEX, 2.0,
              cv::Scalar(20, 20, 20), 4);
  cv::Mat blurred;
  cv::GaussianBlur(plate, blurred, cv::Size(0, 0), 6.0);
  EXPECT_LT(pipeline::plate_sharpness(blurred), 0.2 * pipeline::plate_sharpness(plate));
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

// Reported: two-line plates (motorcycles, autos) were never read, the OCR model reads one line. A
// near-square crop (here 80 x 50 px, aspect 1.6) whose single-line reading is not a plate is also
// read as its two lines joined. The lines share no rows: the overlap the halves had before made the
// top line carry the tops of the lower one, and the joins gained characters (TG07AS5991 for
// TG07Y5599 on the gate clips).
TEST(PlateReader, ATwoLinePlateIsReadAsItsTwoLinesJoined) {
  Rig rig({{"plate_lock_score", 0.5}, {"plate_two_line_max_aspect", 2.5}});
  rig.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  rig.ocr->script = {{"A39HX36", 0.6}, {"AP39", 0.9}, {"HX3636", 0.85}};  // full, top, bottom
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  ASSERT_EQ(rig.ocr->calls, 3);
  ASSERT_TRUE(rig.state.plates.locked());
  EXPECT_EQ(*rig.state.plates.locked(), "AP39HX3636");
  EXPECT_EQ(rig.ocr->sizes[1].width, rig.ocr->sizes[0].width);
  EXPECT_EQ(rig.ocr->sizes[1].height + rig.ocr->sizes[2].height, rig.ocr->sizes[0].height)
      << "the two lines share no rows";
  EXPECT_EQ(rig.ocr->sizes[1].height, rig.ocr->sizes[0].height / 2)
      << "a crop with no visible gap (plain grey) is cut in half";
}

// A single-line plate in a tall crop: one half holds the whole line, the other nothing. The empty
// half has no confidence of its own (0) and must not make the right reading look unsure.
TEST(PlateReader, AnEmptyLineDoesNotLowerTheConfidenceOfTheOther) {
  Rig rig({{"plate_lock_score", 0.5}, {"plate_two_line_max_aspect", 2.5}});
  rig.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  rig.ocr->script = {{"MM05GA051", 0.6}, {"", 0.0}, {"MH05GA0511", 0.85}};  // full, top, bottom
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  ASSERT_EQ(rig.ocr->calls, 3);
  ASSERT_TRUE(rig.state.plates.locked());
  EXPECT_EQ(*rig.state.plates.locked(), "MH05GA0511");

  Rig marks({{"plate_lock_score", 0.5}, {"plate_two_line_max_aspect", 2.5}});
  marks.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  marks.ocr->script = {{"MM05GA051", 0.6}, {"MH05GA0511", 0.85}, {"-.", 0.1}};
  marks.reader->read(marks.frame, marks.vehicle, marks.state);
  ASSERT_TRUE(marks.state.plates.locked()) << "a line of marks only has no characters either";
}

// Two lines that both have characters are still only as sure as the weaker one.
TEST(PlateReader, AJoinIsAsSureAsItsWeakerLine) {
  Rig rig({{"plate_lock_score", 0.5}, {"plate_two_line_max_aspect", 2.5}});
  rig.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  rig.ocr->script = {{"A39HX36", 0.6}, {"AP39", 0.9}, {"HX3636", 0.1}};  // below OCR_MIN_CONF
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  ASSERT_EQ(rig.ocr->calls, 3);
  EXPECT_FALSE(rig.state.plates.locked());
  EXPECT_TRUE(rig.state.plates.candidates().empty());
}

// A single-line reading that is already a valid plate is kept, and the lines are not read at all
// (a single-line plate seen at an angle can look near-square).
TEST(PlateReader, AValidSingleLineReadingIsKeptWithoutReadingTheLines) {
  Rig rig({{"plate_lock_score", 0.5}, {"plate_two_line_max_aspect", 2.5}});
  rig.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  rig.ocr->script = {{"KA01AB1234", 0.8}, {"KA01", 0.95}, {"ZZ", 0.95}};
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 1);
  ASSERT_TRUE(rig.state.plates.locked());
  EXPECT_EQ(*rig.state.plates.locked(), "KA01AB1234");
}

// Regression (measured on the gate clips): a join that is a valid plate and more confident than a
// valid single-line reading used to replace it. The single-line reading always wins.
TEST(PlateReader, AValidSingleLineReadingIsKeptOverAMoreConfidentValidJoin) {
  Rig rig({{"plate_lock_score", 0.5}, {"plate_two_line_max_aspect", 2.5}});
  rig.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  rig.ocr->script = {{"TG07Y5599", 0.55}, {"TG07", 0.95}, {"AS5991", 0.95}};
  rig.reader->read(rig.frame, rig.vehicle, rig.state);
  EXPECT_EQ(rig.ocr->calls, 1);
  ASSERT_TRUE(rig.state.plates.locked());
  EXPECT_EQ(*rig.state.plates.locked(), "TG07Y5599");
}

// The cut goes through the gap between the lines, found as the quietest row of the middle band,
// whatever the plate's colours; a crop with no gap is cut in half.
TEST(TwoLineSplitRow, CutsAtTheGapBetweenTheLines) {
  // 80 x 50: "characters" (vertical stripes) in rows 8-29 and 36-45, a gap in rows 30-35. The
  // middle row (25) is inside the upper line.
  const auto plate = [](cv::Scalar paper, cv::Scalar ink) {
    cv::Mat crop(50, 80, CV_8UC3, paper);
    for (int row = 8; row < 46; ++row) {
      if (row >= 30 && row < 36) continue;
      for (int col = 4; col < 76; col += 6) {
        crop(cv::Rect(col, row, 3, 1)).setTo(ink);
      }
    }
    return crop;
  };
  const int dark_on_light = pipeline::two_line_split_row(plate({240, 240, 240}, {20, 20, 20}));
  EXPECT_GE(dark_on_light, 31) << "through the middle of the gap, not at a line's edge";
  EXPECT_LE(dark_on_light, 34);
  const int light_on_dark = pipeline::two_line_split_row(plate({20, 20, 20}, {240, 240, 240}));
  EXPECT_EQ(light_on_dark, dark_on_light);

  const cv::Mat plain(50, 80, CV_8UC3, cv::Scalar(90, 90, 90));
  EXPECT_EQ(pipeline::two_line_split_row(plain), 25);
  const cv::Mat narrow(16, 1, CV_8UC3, cv::Scalar(90, 90, 90));
  EXPECT_EQ(pipeline::two_line_split_row(narrow), 8);
}

// Wide (single-line) crops, or the feature off: one OCR run as before.
TEST(PlateReader, WideCropsAndTheFeatureOffReadOnce) {
  Rig wide({{"plate_two_line_max_aspect", 2.5}});  // the rig's plate: 100 x 40, aspect 2.5
  wide.reader->read(wide.frame, wide.vehicle, wide.state);
  EXPECT_EQ(wide.ocr->calls, 1);

  Rig off;
  off.plates->boxes = {{100, 250, 180, 300, 0.9, 16}};
  off.reader->read(off.frame, off.vehicle, off.state);
  EXPECT_EQ(off.ocr->calls, 1);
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
