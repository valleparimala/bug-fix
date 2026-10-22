#include <gtest/gtest.h>

#include "GoldenData.hpp"
#include "alpr/PlateVoter.hpp"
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
}  // namespace

TEST(PlateVoter, MatchesPythonSequences) {
  const auto cfg = default_config();
  const auto& cases = sentinel::testing::golden()["voter"];
  ASSERT_GT(cases.size(), 50U);
  std::size_t locks = 0;
  for (std::size_t i = 0; i < cases.size(); ++i) {
    PlateVoter voter;
    for (std::size_t s = 0; s < cases[i]["steps"].size(); ++s) {
      SCOPED_TRACE("sequence " + std::to_string(i) + " step " + std::to_string(s));
      const auto& step = cases[i]["steps"][s];
      const std::string read = step["read"].is_null() ? "" : step["read"].get<std::string>();
      const auto got = voter.submit(read, step["conf"].get<double>(), cfg);
      if (step["expected"].is_null()) {
        EXPECT_FALSE(got.has_value());
      } else {
        ASSERT_TRUE(got.has_value());
        EXPECT_EQ(*got, step["expected"].get<std::string>());
      }
    }
    if (voter.locked()) ++locks;
  }
  EXPECT_GT(locks, 5U) << "golden set should reach the lock path";
}

TEST(PlateVoter, LockIsPermanent) {
  const auto cfg = default_config();
  PlateVoter voter;
  EXPECT_FALSE(voter.submit("KA01AB1234", 0.9, cfg));
  EXPECT_FALSE(voter.submit("KA01AB1234", 0.9, cfg));
  const auto locked = voter.submit("KA01AB1234", 0.9, cfg);  // 2.7 >= 2.0
  ASSERT_TRUE(locked.has_value());
  EXPECT_EQ(*locked, "KA01AB1234");
  // A stronger rival afterwards must not displace it.
  EXPECT_EQ(voter.submit("MH12DE1432", 1.0, cfg), locked);
  EXPECT_EQ(voter.locked(), locked);
}

TEST(PlateVoter, IgnoresLowConfidenceAndInvalidText) {
  const auto cfg = default_config();
  PlateVoter voter;
  for (int i = 0; i < 20; ++i) {
    EXPECT_FALSE(voter.submit("KA01AB1234", 0.29, cfg));  // below OCR_MIN_CONF
    EXPECT_FALSE(voter.submit("NOTAPLATE", 0.99, cfg));   // fails the Indian pattern
  }
  EXPECT_FALSE(voter.locked());
}
