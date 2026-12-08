#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "Config.h"
#include "GoldenConfig.h"
#include "GoldenData.h"
#include "OcrBudget.h"
#include "VehicleRegistry.h"

using namespace sentinel::alpr;

namespace {
sentinel::core::AppConfig default_config() {
  return sentinel::core::AppConfig::from_env(
      [](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        return std::nullopt;
      });
}

// Counter formatted exactly like the golden generator's fake uuid4: 00000001, 00000002, ...
VehicleRegistry::IdSuffixGenerator counting_ids() {
  return [n = 0]() mutable {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(++n));
    return std::string(buf);
  };
}

Observation to_obs(const nlohmann::json& o, std::vector<int>& live) {
  Observation obs;
  obs.camera_id = o["camera"].get<std::string>();
  obs.track_id = o["track"].get<int>();
  obs.bbox = {o["bbox"][0], o["bbox"][1], o["bbox"][2], o["bbox"][3]};
  obs.category = o["category"].is_null() ? "" : o["category"].get<std::string>();
  obs.now = o["now"].get<double>();
  obs.frame_w = o["fw"].get<int>();
  obs.frame_h = o["fh"].get<int>();
  live = o["live"].get<std::vector<int>>();
  obs.live_track_ids = &live;
  return obs;
}
}  // namespace

TEST(VehicleRegistry, CompatibleClassGroups) {
  EXPECT_TRUE(compatible_class("car", "suv"));
  EXPECT_FALSE(compatible_class("car", "bus"));
  EXPECT_FALSE(compatible_class("motorcycle", "truck"));
  EXPECT_TRUE(compatible_class("unknown", "bus"));  // no information: do not veto
  EXPECT_TRUE(compatible_class("", "car"));
}

TEST(VehicleRegistry, ExpireRemovesStaleVehicles) {
  const auto cfg = default_config();
  VehicleRegistry registry(cfg, counting_ids());
  Observation o{"cam", 1, {0, 0, 100, 100}, "car", 0.0, 1280, 720};
  registry.observe(o);
  EXPECT_EQ(registry.size(), 1U);
  EXPECT_EQ(registry.expire(5.0), 0U);   // within the 10 s grace
  EXPECT_EQ(registry.expire(10.5), 1U);  // beyond it
  EXPECT_EQ(registry.size(), 0U);
  EXPECT_FALSE(registry.has_camera("cam"));
}

// The departure log sees each expired vehicle once, with its final state, before it is dropped.
TEST(VehicleRegistry, ExpireReportsEachDroppedVehicleOnce) {
  const auto cfg = default_config();
  VehicleRegistry registry(cfg, counting_ids());
  registry.observe({"cam", 1, {0, 0, 100, 100}, "car", 0.0, 1280, 720});
  registry.observe({"cam", 2, {600, 300, 700, 400}, "bus", 8.0, 1280, 720});
  std::vector<std::string> gone;
  const auto record = [&](const VehicleState& s) {
    gone.push_back(s.stable_id + " " + s.final_category);
  };
  EXPECT_EQ(registry.expire(10.5, record), 1U);
  EXPECT_EQ(gone, (std::vector<std::string>{"cam_00000001 car"}));
  EXPECT_EQ(registry.expire(10.5, record), 0U);
  EXPECT_EQ(gone.size(), 1U) << "a vehicle is reported only once";
  EXPECT_EQ(registry.size(), 1U);
}

TEST(VehicleRegistry, StitchesNewTrackIdToSameVehicle) {
  const auto cfg = default_config();
  VehicleRegistry registry(cfg, counting_ids());
  Observation first{"cam", 7, {100, 100, 200, 200}, "car", 0.0, 1280, 720};
  const auto a = registry.observe(first);
  EXPECT_TRUE(a.is_new);
  const std::string id = a.state.stable_id;

  Observation reassigned{"cam", 99, {104, 102, 204, 202}, "car", 0.2, 1280, 720};
  const auto b = registry.observe(reassigned);
  EXPECT_FALSE(b.is_new);
  EXPECT_TRUE(b.stitched);
  EXPECT_EQ(b.state.stable_id, id);
  EXPECT_EQ(b.state.track_id, 99);

  Observation other_class{"cam", 123, {104, 102, 204, 202}, "bus", 0.4, 1280, 720};
  EXPECT_TRUE(registry.observe(other_class).is_new) << "class mismatch must veto the stitch";
}

// The callback's per-vehicle bookkeeping: stable ids (with the stitch gates), class vote, OCR
// budget decision, plate voting and the split of a stitched track whose plate disagrees - replayed
// against the real Python functions under 5 configurations.
TEST(VehicleRegistry, MatchesPythonScenarios) {
  const auto& variants = sentinel::testing::golden()["registry"];
  ASSERT_EQ(variants.size(), 5U);
  std::size_t stitches = 0;
  std::size_t checked_categories = 0;
  std::size_t splits = 0;
  std::size_t skips = 0;

  for (const auto& variant : variants) {
    const auto cfg = sentinel::testing::golden_config(variant["config"]);
    const auto& scenarios = variant["scenarios"];
    for (std::size_t sc = 0; sc < scenarios.size(); ++sc) {
      VehicleRegistry registry(cfg, counting_ids());
      for (std::size_t f = 0; f < scenarios[sc]["frames"].size(); ++f) {
        const auto& frame = scenarios[sc]["frames"][f];
        registry.expire(frame["now"].get<double>());
        for (std::size_t k = 0; k < frame["obs"].size(); ++k) {
          SCOPED_TRACE("config " + variant["config"].dump() + " scenario " + std::to_string(sc) +
                       " frame " + std::to_string(f) + " obs " + std::to_string(k));
          std::vector<int> live;
          const auto& o = frame["obs"][k];
          const auto result = registry.observe(to_obs(o, live));
          const auto& want = frame["expected"][k];
          VehicleState* state = &result.state;
          if (result.stitched) ++stitches;
          ++state->frames_seen;

          const auto skip = ocr_skip_reason(*state, cfg);
          if (want["skip"].is_null()) {
            EXPECT_FALSE(skip.has_value());
          } else {
            ASSERT_TRUE(skip.has_value());
            EXPECT_STREQ(*skip, want["skip"].get<std::string>().c_str());
            ++skips;
          }
          bool split = false;
          if (!skip) {
            ASSERT_FALSE(o["read"].is_null());
            state->last_ocr_frame = state->frames_seen;
            ++state->ocr_reads;
            std::optional<std::string> plate;
            if (!o["read"]["plate"].is_null()) plate = o["read"]["plate"].get<std::string>();
            if (state->plates.submit(plate, o["read"]["w"].get<double>(), cfg).relocked) {
              state->has_plate = false;
            }
            if (state->plates.split_pending()) {
              state = &registry.split_stitched(*state, o["now"].get<double>());
              split = true;
              ++splits;
            }
          }
          EXPECT_EQ(state->stable_id, want["stable_id"].get<std::string>());
          EXPECT_EQ(split, want["split"].get<bool>());
          EXPECT_EQ(
              state->plates.locked().value_or("<none>"),
              want["locked"].is_null() ? std::string("<none>") : want["locked"].get<std::string>());
          EXPECT_EQ(state->ocr_reads, want["ocr_reads"].get<int>());
          EXPECT_EQ(state->frames_seen, want["frames_seen"].get<int>());
          EXPECT_EQ(state->track_id, want["track_id"].get<int>());
          if (!want["category_tie"].get<bool>()) {
            const std::string want_cat =
                want["final_category"].is_null() ? "" : want["final_category"].get<std::string>();
            EXPECT_EQ(state->final_category, want_cat);
            ++checked_categories;
          }
        }
        // Same set of live vehicles, in the same (creation) order.
        const auto& active = frame["active"];
        ASSERT_EQ(registry.size(), active.size()) << "scenario " << sc << " frame " << f;
        std::size_t i = 0;
        for (const VehicleState& s : registry.states()) {
          EXPECT_EQ(s.stable_id, active[i][0].get<std::string>());
          EXPECT_EQ(s.track_id, active[i][1].get<int>());
          ++i;
        }
      }
    }
  }
  EXPECT_GT(stitches, 20U) << "golden set must exercise ID stitching";
  EXPECT_GT(splits, 5U) << "golden set must exercise the stitch split";
  EXPECT_GT(skips, 1000U);
  EXPECT_GT(checked_categories, 2000U);
}

TEST(VehicleRegistry, StitchMinScoreBoundaryIsInclusive) {
  // An identical box scores exactly 1.0 (overlap 1, distance 0): STITCH_MIN_SCORE=1.0 still
  // stitches.
  const auto cfg = sentinel::testing::golden_config({{"stitch_min_score", 1.0}});
  VehicleRegistry registry(cfg, counting_ids());
  registry.observe({"cam", 7, {100, 100, 200, 200}, "car", 0.0, 1280, 720});
  const auto again = registry.observe({"cam", 8, {100, 100, 200, 200}, "car", 0.2, 1280, 720});
  EXPECT_TRUE(again.stitched);
}

TEST(VehicleRegistry, SplitKeepsTheStitchTimeAsFirstSeenAndTheOldPlate) {
  const auto cfg = sentinel::testing::golden_config(
      {{"stitch_split_on_plate_conflict", true}, {"plate_lock_score", 0.5}});
  VehicleRegistry registry(cfg, counting_ids());
  VehicleState* state =
      &registry.observe({"cam", 7, {100, 100, 200, 200}, "car", 1.0, 1280, 720}).state;
  state->plates.submit("KA01AB1234", 0.9, cfg);
  ASSERT_TRUE(state->plates.locked());

  const auto stitched = registry.observe({"cam", 8, {102, 100, 202, 200}, "car", 5.0, 1280, 720});
  ASSERT_TRUE(stitched.stitched);
  state = &stitched.state;
  ASSERT_TRUE(state->plates.needs_reverify());
  state->plates.submit("MH12DE1432", 0.9, cfg);  // a different car's plate: 8+ edits away
  ASSERT_TRUE(state->plates.split_pending());

  VehicleState& fresh = registry.split_stitched(*state, 9.0);
  EXPECT_DOUBLE_EQ(fresh.first_seen, 5.0) << "the new vehicle starts when the track was stitched";
  EXPECT_EQ(fresh.plates.locked(), std::optional<std::string>("MH12DE1432"));
  EXPECT_EQ(state->plates.locked(), std::optional<std::string>("KA01AB1234"))
      << "old vehicle keeps its plate";
  EXPECT_EQ(state->track_id, -1);
}

namespace {
sentinel::core::AppConfig budget_config(const char* budget) {
  return sentinel::core::AppConfig::from_env(
      [budget](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "PLATE_ATTEMPTS_BUDGET") return std::string(budget);
        return std::nullopt;
      });
}

// Runs `frames` frames of one vehicle whose box area is `area(frame)`; returns the plate-detector
// runs the budget allowed.
int plate_runs(const sentinel::core::AppConfig& cfg, int frames,
               const std::function<double(int)>& area) {
  VehicleState state;
  int runs = 0;
  for (int f = 1; f <= frames; ++f) {
    state.frames_seen = f;
    if (plate_attempt_due(state, cfg, area(f))) {
      record_plate_attempt(state);
      ++runs;
    }
  }
  return runs;
}
}  // namespace

// Real footage: the plate detector, not the OCR, used ~72% of a core, because every unlocked
// vehicle ran it on every frame. A budget slows it down after 10 runs; an approaching vehicle earns
// more.
TEST(PlateAttemptBudget, IsOffUnlessConfigured) {
  EXPECT_EQ(plate_runs(budget_config("0"), 100, [](int) { return 30000.0; }), 100);
}

TEST(PlateAttemptBudget, FullRateForTheBudgetThenAboutOnceASecond) {
  // 10 at full rate (frames 1-10), then every 5th frame: 15, 20, ..., 100 = 18 more.
  EXPECT_EQ(plate_runs(budget_config("10"), 100, [](int) { return 30000.0; }), 28);
}

TEST(PlateAttemptBudget, AnApproachingVehicleEarnsAFreshBudget) {
  // The box doubles in area every 40 frames: each 1.5x growth restarts the budget.
  const auto growing = [](int f) { return 10000.0 * std::pow(2.0, f / 40.0); };
  const int same_size = plate_runs(budget_config("10"), 120, [](int) { return 10000.0; });
  EXPECT_GT(plate_runs(budget_config("10"), 120, growing), same_size + 15);
}

TEST(PlateAttemptBudget, SettingsAreValidated) {
  const auto with = [](const char* name, const char* value) {
    return sentinel::core::AppConfig::from_env(
        [=](std::string_view n) -> std::optional<std::string> {
          if (n == "RABBITMQ_URL") return std::string("amqp://x");
          if (n == name) return std::string(value);
          return std::nullopt;
        });
  };
  EXPECT_THROW((void)with("PLATE_ATTEMPTS_BUDGET", "-1"), sentinel::core::ConfigError);
  EXPECT_THROW((void)with("PLATE_ATTEMPTS_SLOW_EVERY_N", "0"), sentinel::core::ConfigError);
  EXPECT_THROW((void)with("PLATE_ATTEMPTS_RESET_GROWTH", "1.0"), sentinel::core::ConfigError);
}
