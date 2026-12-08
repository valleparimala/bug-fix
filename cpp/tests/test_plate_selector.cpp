#include <gtest/gtest.h>

#include "Config.h"
#include "GoldenData.h"
#include "PlateSelector.h"

using namespace sentinel::alpr;

namespace {
sentinel::core::AppConfig default_config() {
  return sentinel::core::AppConfig::from_env(
      [](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        return std::nullopt;
      });
}
}  // namespace

TEST(PlateSelector, MatchesPythonOnGoldenCases) {
  const auto cfg = default_config();
  const auto& cases = sentinel::testing::golden()["choose"];
  ASSERT_GT(cases.size(), 100U);
  std::size_t chosen = 0;
  for (std::size_t i = 0; i < cases.size(); ++i) {
    SCOPED_TRACE("case " + std::to_string(i));
    std::vector<PlateBox> plates;
    for (const auto& p : cases[i]["plates"]) {
      plates.push_back({p[0], p[1], p[2], p[3], p[4], p[5]});
    }
    const auto got =
        choose_plate_candidate(cases[i]["vehicle"][0], cases[i]["vehicle"][1], plates, cfg);
    const auto& want = cases[i]["expected"];
    if (want.is_null()) {
      EXPECT_FALSE(got.has_value());
    } else {
      ASSERT_TRUE(got.has_value());
      ++chosen;
      EXPECT_EQ(got->x1, want[0].get<int>());
      EXPECT_EQ(got->y1, want[1].get<int>());
      EXPECT_EQ(got->x2, want[2].get<int>());
      EXPECT_EQ(got->y2, want[3].get<int>());
      EXPECT_DOUBLE_EQ(got->conf, want[4].get<double>());
    }
  }
  EXPECT_GT(chosen, 50U) << "golden set should exercise the selecting path, not only rejections";
}

TEST(PlateSelector, RejectsTooSmallAndBadAspect) {
  const auto cfg = default_config();
  EXPECT_FALSE(choose_plate_candidate(400, 300, {{0, 0, 9, 5, 0.9, 16}}, cfg));    // too narrow
  EXPECT_FALSE(choose_plate_candidate(400, 300, {{0, 0, 40, 4, 0.9, 16}}, cfg));   // too short
  EXPECT_FALSE(choose_plate_candidate(400, 300, {{0, 0, 20, 20, 0.9, 16}}, cfg));  // aspect 1.0
  EXPECT_TRUE(choose_plate_candidate(400, 300, {{0, 0, 60, 20, 0.9, 16}}, cfg));   // aspect 3.0
}
