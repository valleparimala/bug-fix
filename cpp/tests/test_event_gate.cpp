#include <gtest/gtest.h>

#include "Config.h"
#include "EventGate.h"
#include "GoldenData.h"
#include "VehicleState.h"

using sentinel::alpr::VehicleState;
using sentinel::events::should_publish;

namespace {
sentinel::core::AppConfig config_with_heartbeat(double heartbeat) {
  return sentinel::core::AppConfig::from_env(
      [heartbeat](std::string_view name) -> std::optional<std::string> {
        if (name == "RABBITMQ_URL") return std::string("amqp://x");
        if (name == "EVENT_HEARTBEAT_SECONDS") return std::to_string(heartbeat);
        return std::nullopt;
      });
}
}  // namespace

TEST(EventGate, MatchesPythonSequences) {
  const auto& cases = sentinel::testing::golden()["gate"];
  ASSERT_GT(cases.size(), 50U);
  std::size_t published = 0;
  for (std::size_t i = 0; i < cases.size(); ++i) {
    const auto cfg = config_with_heartbeat(cases[i]["heartbeat"].get<double>());
    VehicleState state;
    state.first_seen = cases[i]["first_seen"].get<double>();
    for (std::size_t s = 0; s < cases[i]["steps"].size(); ++s) {
      SCOPED_TRACE("case " + std::to_string(i) + " step " + std::to_string(s));
      const auto& step = cases[i]["steps"][s];
      const bool got =
          should_publish(state, step["has_plate"].get<bool>(), step["now"].get<double>(), cfg);
      EXPECT_EQ(got, step["expected"].get<bool>());
      if (got) ++published;
    }
  }
  EXPECT_GT(published, 100U);
}

TEST(EventGate, WaitsForMaturityThenFiresOnce) {
  const auto cfg = config_with_heartbeat(0.0);
  VehicleState state;
  state.first_seen = 0.0;
  EXPECT_FALSE(should_publish(state, false, 1.0, cfg));  // younger than 1.5 s
  EXPECT_TRUE(should_publish(state, false, 1.5, cfg));   // matured
  EXPECT_FALSE(should_publish(state, false, 3.0, cfg));  // no repeat without heartbeat
  EXPECT_TRUE(should_publish(state, true, 3.2, cfg));    // plate newly found
  EXPECT_FALSE(should_publish(state, true, 3.4, cfg));
}
