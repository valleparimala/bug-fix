#include <gtest/gtest.h>

#include <cstdio>

#include "GoldenData.hpp"
#include "alpr/VehicleRegistry.hpp"
#include "core/Config.hpp"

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

Observation to_obs(const nlohmann::json& o) {
  Observation obs;
  obs.camera_id = o["camera"].get<std::string>();
  obs.track_id = o["track"].get<int>();
  obs.bbox = {o["bbox"][0], o["bbox"][1], o["bbox"][2], o["bbox"][3]};
  obs.category = o["category"].is_null() ? "" : o["category"].get<std::string>();
  obs.now = o["now"].get<double>();
  obs.frame_w = o["fw"].get<int>();
  obs.frame_h = o["fh"].get<int>();
  return obs;
}
}  // namespace

TEST(VehicleRegistry, MatchesPythonScenarios) {
  const auto cfg = default_config();
  const auto& scenarios = sentinel::testing::golden()["registry"];
  ASSERT_GT(scenarios.size(), 10U);
  std::size_t stitches = 0;
  std::size_t checked_categories = 0;

  for (std::size_t sc = 0; sc < scenarios.size(); ++sc) {
    VehicleRegistry registry(cfg, counting_ids());
    for (std::size_t f = 0; f < scenarios[sc]["frames"].size(); ++f) {
      const auto& frame = scenarios[sc]["frames"][f];
      registry.expire(frame["now"].get<double>());
      for (std::size_t k = 0; k < frame["obs"].size(); ++k) {
        SCOPED_TRACE("scenario " + std::to_string(sc) + " frame " + std::to_string(f) + " obs " +
                     std::to_string(k));
        const auto result = registry.observe(to_obs(frame["obs"][k]));
        const auto& want = frame["expected"][k];
        EXPECT_EQ(result.state.stable_id, want["stable_id"].get<std::string>());
        if (result.stitched) ++stitches;
        if (!want["category_tie"].get<bool>()) {
          const std::string want_cat =
              want["final_category"].is_null() ? "" : want["final_category"].get<std::string>();
          EXPECT_EQ(result.state.final_category, want_cat);
          ++checked_categories;
        }
      }
      EXPECT_EQ(registry.size(), frame["active_after"].get<std::size_t>())
          << "scenario " << sc << " frame " << f;
    }
  }
  EXPECT_GT(stitches, 5U) << "golden set must exercise ID stitching";
  EXPECT_GT(checked_categories, 500U);
}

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
