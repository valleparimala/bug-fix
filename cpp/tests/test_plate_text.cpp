#include <gtest/gtest.h>

#include "GoldenData.hpp"
#include "alpr/PlateText.hpp"

using namespace sentinel::alpr;

TEST(PlateText, PatternMatchesPython) {
  for (const auto& c : sentinel::testing::golden()["plate_match"]) {
    const auto text = c["in"].get<std::string>();
    EXPECT_EQ(is_indian_plate(text), c["expected"].get<bool>()) << "'" << text << "'";
  }
}

TEST(PlateText, CleanMatchesPython) {
  for (const auto& c : sentinel::testing::golden()["clean"]) {
    EXPECT_EQ(clean_plate_text(c["in"].get<std::string>()), c["expected"].get<std::string>());
  }
}

TEST(PlateText, SanitizeMatchesPython) {
  const auto& cases = sentinel::testing::golden()["sanitize"];
  ASSERT_GT(cases.size(), 100U);
  for (const auto& c : cases) {
    const auto in = c["in"].get<std::string>();
    EXPECT_EQ(sanitize_plate_text(in), c["expected"].get<std::string>()) << "input " << in;
  }
}

TEST(PlateText, SanitizeFixesPositionalConfusions) {
  // Letters in digit slots and digits in letter slots of a 10-character plate.
  EXPECT_EQ(sanitize_plate_text("KAO1ABI234"), "KA01AB1234");
  EXPECT_EQ(sanitize_plate_text("5A01AB1234"), "SA01AB1234");
}

TEST(PlateText, NonStandardLengthIsUnchanged) {
  EXPECT_EQ(sanitize_plate_text("KAO1AB123"), "KAO1AB123");
  EXPECT_EQ(sanitize_plate_text(""), "");
}

// ---- pi_optimization: layout-aware normalisation + edit distance (vs. the real Python) ----

#include <nlohmann/json.hpp>

#include "GoldenConfig.hpp"
#include "GoldenData.hpp"

TEST(PlateRules, NormalisationMatchesPythonUnderTenConfigurations) {
  const auto& variants = sentinel::testing::golden()["normalize"];
  ASSERT_EQ(variants.size(), 10U);
  std::size_t resolved = 0;
  std::size_t corrected = 0;
  for (const auto& variant : variants) {
    const auto cfg = sentinel::testing::golden_config(variant["config"]);
    const sentinel::alpr::PlateRules rules(cfg);
    for (const auto& c : variant["cases"]) {
      SCOPED_TRACE("config " + variant["config"].dump() + " input " + c["in"].get<std::string>());
      const auto got = rules.resolve(c["in"].get<std::string>());
      if (c["expected"].is_null()) {
        EXPECT_FALSE(got.has_value());
        continue;
      }
      ASSERT_TRUE(got.has_value());
      EXPECT_EQ(got->plate, c["expected"][0].get<std::string>());
      EXPECT_EQ(got->edits, c["expected"][1].get<int>());
      ++resolved;
      if (got->edits > 0) ++corrected;
    }
  }
  EXPECT_GT(resolved, 500U);
  EXPECT_GT(corrected, 200U) << "golden set must exercise corrections and trims";
}

TEST(PlateRules, EditDistanceMatchesPython) {
  for (const auto& c : sentinel::testing::golden()["edit_distance"]) {
    EXPECT_EQ(
        sentinel::alpr::plate_edit_distance(c["a"].get<std::string>(), c["b"].get<std::string>()),
        c["expected"].get<int>());
  }
}
