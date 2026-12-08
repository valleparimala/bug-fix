// End-to-end parity: the C++ pipeline vs the REAL Python worker callback (demo_paddle.py) on two
// interleaved cameras (golden/golden_e2e.json, recorded by gen_e2e_golden.py). Needs the private
// models and the derived frames; skips itself otherwise.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <set>

#include "AlprPipeline.h"
#include "DetectorEngine.h"
#include "FrameBudget.h"
#include "GoldenConfig.h"
#include "OcrEngine.h"

using namespace sentinel;
using Json = nlohmann::json;

namespace {

const std::string kTests = SENTINEL_TESTS_DIR;

std::string models_dir() {
  // NOLINTNEXTLINE(concurrency-mt-unsafe): single-threaded test setup.
  const char* env = std::getenv("SENTINEL_MODELS_DIR");
  return env != nullptr ? std::string(env) : std::string(SENTINEL_MODELS_DIR);
}

bool exists(const std::string& p) { return std::ifstream(p).good(); }

std::unique_ptr<infer::DetectorEngine> detector(const std::string& file) {
  infer::BackendOptions options;
  options.input_shapes = {{"image", {1, 3, 640, 640}}, {"scale_factor", {1, 2}}};
  return std::make_unique<infer::DetectorEngine>(
      infer::load_model(models_dir() + "/" + file, options), 640);
}

void run_e2e(const std::string& golden_file, bool allow_env_override) {
  // Shadow mode: SENTINEL_E2E_GOLDEN / SENTINEL_E2E_FRAMES point at a recording of real footage
  // (gen_e2e_golden.py --real); by default the committed synthetic-plate recording is used.
  // NOLINTBEGIN(concurrency-mt-unsafe): tests are single-threaded at this point.
  const char* golden_env = allow_env_override ? std::getenv("SENTINEL_E2E_GOLDEN") : nullptr;
  const char* frames_env = allow_env_override ? std::getenv("SENTINEL_E2E_FRAMES") : nullptr;
  // NOLINTEND(concurrency-mt-unsafe)
  const std::string golden_path =
      golden_env != nullptr ? golden_env : kTests + "/golden/" + golden_file;
  const std::string frames_dir =
      frames_env != nullptr ? std::string(frames_env) + "/" : kTests + "/fixtures_e2e/";
  for (const char* f :
       {"stage1_vehicle.onnx", "stage2_plate.onnx", "ocr_rec.onnx", "en_dict.txt"}) {
    if (!exists(models_dir() + "/" + f))
      GTEST_SKIP() << "missing model " << f << " (dev.ps1 export)";
  }
  if (!exists(golden_path)) GTEST_SKIP() << "missing " << golden_file << " (dev.ps1 golden-e2e)";
  if (!exists(frames_dir + "frame000_camA.jpg"))
    GTEST_SKIP() << "missing e2e frames (dev.ps1 golden-e2e)";

  std::ifstream in(golden_path);
  const Json golden = Json::parse(in);

  double now = 0.0;
  int vehicle_ids = 0;
  // The settings the Python worker ran with are recorded in the golden file itself.
  const core::AppConfig config = sentinel::testing::golden_config(golden["config"]);
  pipeline::FrameBudget budget(config);
  pipeline::AlprPipeline pipe(
      config, detector("stage1_vehicle.onnx"), detector("stage2_plate.onnx"),
      std::make_unique<infer::OcrEngine>(infer::load_model(models_dir() + "/ocr_rec.onnx", {}),
                                         models_dir() + "/en_dict.txt"),
      [&vehicle_ids] {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(++vehicle_ids));
        return std::string(buf);
      },
      [&now] { return now; });

  std::size_t published = 0;
  std::size_t plate_events = 0;
  std::size_t max_active = 0;
  std::size_t locked_vehicles = 0;
  std::size_t dropped = 0;

  for (std::size_t n = 0; n < golden["frames"].size(); ++n) {
    const Json& rec = golden["frames"][n];
    SCOPED_TRACE("callback " + std::to_string(n) + " " + rec["file"].get<std::string>());
    const cv::Mat frame = cv::imread(frames_dir + rec["file"].get<std::string>(), cv::IMREAD_COLOR);
    ASSERT_FALSE(frame.empty());
    now = rec["timestamp"].get<double>();

    // The frame budget drops frames before decoding (the Worker does this in C++).
    pipeline::FrameResult out;
    if (const auto drop = budget.drop_reason(rec["camera_id"].get<std::string>(), now, now)) {
      ++dropped;
      ASSERT_TRUE(rec["events"].empty()) << "Python published for a frame the budget drops";
    } else {
      out = pipe.process(rec["camera_id"].get<std::string>(), frame);
    }

    // 1) What the worker published.
    const Json& events = rec["events"];
    ASSERT_EQ(out.publish, !events.empty()) << "publish decision differs";
    if (out.publish) {
      ++published;
      const Json& want = events[0]["detections"];
      ASSERT_EQ(out.detections.size(), want.size());
      for (std::size_t i = 0; i < want.size(); ++i) {
        const auto& g = out.detections[i];
        EXPECT_EQ(g.class_name, want[i]["class_name"].get<std::string>());
        EXPECT_NEAR(g.confidence, want[i]["confidence"].get<double>(),
                    1e-5);  // ONNX vs Paddle float noise
        EXPECT_EQ(g.bbox.x, want[i]["bbox"]["x"].get<int>());
        EXPECT_EQ(g.bbox.y, want[i]["bbox"]["y"].get<int>());
        EXPECT_EQ(g.bbox.w, want[i]["bbox"]["w"].get<int>());
        EXPECT_EQ(g.bbox.h, want[i]["bbox"]["h"].get<int>());
        EXPECT_EQ(g.track_id, want[i]["track_id"].get<int>());
        EXPECT_EQ(g.stable_vehicle_id, want[i]["stable_vehicle_id"].get<std::string>());
        EXPECT_NEAR(g.first_seen, want[i]["first_seen"].get<double>(), 1e-9);
        ASSERT_EQ(g.license_plate.has_value(), want[i].contains("license_plate"));
        if (g.license_plate) {
          EXPECT_EQ(*g.license_plate, want[i]["license_plate"].get<std::string>());
          ++plate_events;
        }
      }
      std::set<std::string> got_sit(out.situations.begin(), out.situations.end());
      std::set<std::string> want_sit;
      for (const auto& s : events[0]["situations"]) want_sit.insert(s.get<std::string>());
      EXPECT_EQ(got_sit, want_sit);
    }

    // 2) The worker's internal state after the frame.
    const Json& want_state = rec["state"];
    const auto& got_state = pipe.vehicles();
    ASSERT_EQ(got_state.size(), want_state.size()) << "number of active vehicles differs";
    max_active = std::max(max_active, got_state.size());
    std::size_t i = 0;
    for (const alpr::VehicleState& s : got_state) {
      const Json& w = want_state[i++];
      EXPECT_EQ(s.stable_id, w["stable_id"].get<std::string>());
      EXPECT_EQ(s.camera_id, w["camera_id"].get<std::string>());
      EXPECT_EQ(s.track_id, w["track_id"].get<int>());
      EXPECT_NEAR(s.first_seen, w["first_seen"].get<double>(), 1e-9);
      EXPECT_NEAR(s.last_seen, w["last_seen"].get<double>(), 1e-9);
      EXPECT_EQ(s.bbox.x1, w["bbox"][0].get<int>());
      EXPECT_EQ(s.bbox.y1, w["bbox"][1].get<int>());
      EXPECT_EQ(s.bbox.x2, w["bbox"][2].get<int>());
      EXPECT_EQ(s.bbox.y2, w["bbox"][3].get<int>());
      EXPECT_EQ(s.final_category, w["final_category"].get<std::string>());
      EXPECT_EQ(s.published_initial, w["published_initial"].get<bool>());
      EXPECT_EQ(s.has_plate, w["has_plate"].get<bool>());
      EXPECT_NEAR(s.last_published, w["last_published"].get<double>(), 1e-9);
      EXPECT_EQ(s.plates.locked().has_value(), !w["locked_plate"].is_null());
      if (s.plates.locked()) {
        EXPECT_EQ(*s.plates.locked(), w["locked_plate"].get<std::string>());
        ++locked_vehicles;
      }
      ASSERT_EQ(s.plates.candidates().size(), w["plate_candidates"].size());
      for (const auto& vote : s.plates.candidates()) {
        ASSERT_TRUE(w["plate_candidates"].contains(vote.plate)) << vote.plate;
        EXPECT_NEAR(vote.score, w["plate_candidates"][vote.plate].get<double>(), 1e-4);
      }
    }

    // 3) Which cameras still own a tracker.
    std::vector<std::string> want_trackers;
    for (const auto& c : rec["trackers"]) want_trackers.push_back(c.get<std::string>());
    EXPECT_EQ(pipe.tracker_cameras(), want_trackers);
  }

  EXPECT_GE(published, 3U);
  EXPECT_GE(plate_events, 1U) << "the sequence must exercise plate reading and locking";
  EXPECT_GT(locked_vehicles, 0U);
  EXPECT_GE(max_active, 5U);
  std::cout << "[ INFO ] e2e: " << golden["frames"].size() << " callbacks, " << published
            << " events (" << plate_events << " detections with a plate), up to " << max_active
            << " active vehicles, " << dropped << " frames dropped by the budget\n";
}

}  // namespace

TEST(ModelParity, EndToEndMatchesTheRealWorkerCallback) { run_e2e("golden_e2e.json", true); }

// The same worker with the pi_optimization features switched on (OCR budget, plate validation and
// correction, relock, stitch gates + split, frame budget): see scripts/golden_e2e_pi.ps1.
TEST(ModelParity, EndToEndWithPiOptimizationSettings) { run_e2e("golden_e2e_pi.json", false); }
