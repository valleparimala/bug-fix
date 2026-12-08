#include <gtest/gtest.h>

#include "GoldenData.h"
#include "PlateText.h"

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

#include "GoldenConfig.h"
#include "GoldenData.h"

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

// The settings of .env.example: state codes are checked and Bharat series plates are accepted.
TEST(PlateRules, StateCodeCheckRejectsImpossibleStatesAndBharatSeriesIsAccepted) {
  const auto cfg = sentinel::testing::golden_config(
      {{"plate_validate_state_code", true}, {"plate_allow_bh", true}});
  const sentinel::alpr::PlateRules rules(cfg);
  EXPECT_FALSE(rules.resolve("RP33F7999")) << "RP is not a state";
  EXPECT_FALSE(rules.resolve("SO73S9670"));
  ASSERT_TRUE(rules.resolve("AP33KF7999"));
  EXPECT_EQ(rules.resolve("AP33KF7999")->plate, "AP33KF7999");
  ASSERT_TRUE(rules.resolve("TG09AB1234")) << "Telangana";
  ASSERT_TRUE(rules.resolve("22BH1234AA"));
  EXPECT_EQ(rules.resolve("22BH1234AA")->plate, "22BH1234AA");
  ASSERT_TRUE(rules.resolve("22BH1234A"));
  const auto fixed = rules.resolve("22BHI234AA");  // I read for 1 in the number
  ASSERT_TRUE(fixed);
  EXPECT_EQ(fixed->plate, "22BH1234AA");
  EXPECT_EQ(fixed->edits, 1);
}

// Reported: only 2-digit districts were read, so Delhi plates such as DL1CAB1234 were mangled or
// rejected (the archiver already accepted them).
TEST(PlateRules, OneDigitDistrictsAreReadWhenEnabled) {
  const auto off = sentinel::testing::golden_config({{"plate_validate_state_code", true}});
  EXPECT_FALSE(sentinel::alpr::PlateRules(off).resolve("DL1CAB1234")) << "the old behaviour";

  const auto cfg = sentinel::testing::golden_config(
      {{"plate_validate_state_code", true}, {"plate_one_digit_district", true}});
  const sentinel::alpr::PlateRules rules(cfg);
  for (const char* plate : {"DL1CAB1234", "DL3CA1234", "DL8SAF1234"}) {
    const auto read = rules.resolve(plate);
    ASSERT_TRUE(read) << plate;
    EXPECT_EQ(read->plate, plate);
    EXPECT_EQ(read->edits, 0) << plate;
  }
  const auto fixed = rules.resolve("DLICAB1234");  // I read for the 1 of the district
  ASSERT_TRUE(fixed);
  EXPECT_EQ(fixed->plate, "DL1CAB1234");
  EXPECT_EQ(fixed->edits, 1);
  // A 2-digit district still wins whenever it reads at least as well.
  for (const char* plate : {"MH12AB1234", "AP39HX3636", "KA05MN9876"}) {
    EXPECT_EQ(rules.resolve(plate)->plate, plate);
  }
}

// Regression seen on site (2026-11-06): with 1-digit districts allowed for every state, AP reads
// that dropped a district digit became "valid" plates and won votes. They are only allowed for the
// states in PLATE_ONE_DIGIT_DISTRICT_STATES (default DL).
TEST(PlateRules, OneDigitDistrictsDoNotTurnTruncatedReadsOfOtherStatesIntoPlates) {
  const auto cfg = sentinel::testing::golden_config(
      {{"plate_validate_state_code", true}, {"plate_one_digit_district", true}});
  const sentinel::alpr::PlateRules rules(cfg);
  // Outside Delhi every read resolves exactly as with the feature off: truncated reads (a dropped
  // district digit), clean plates, near misses.
  const auto off = sentinel::testing::golden_config({{"plate_validate_state_code", true}});
  const sentinel::alpr::PlateRules rules_off(off);
  for (const char* text : {"AP3HX3636", "AP2BX2586", "MH1AB1234", "KA5MN9876", "TG7A5599",
                           "AP29BX2586", "AP29BX258", "AP39HXX3636", "MH05GA0511", "HH05GA0511"}) {
    const auto a = rules.resolve(text);
    const auto b = rules_off.resolve(text);
    EXPECT_EQ(a.has_value(), b.has_value()) << text;
    if (a && b) {
      EXPECT_EQ(a->plate, b->plate) << text;
    }
  }
  EXPECT_TRUE(rules.resolve("DL1CAB1234")) << "Delhi still works";
  const auto with_hr =
      sentinel::testing::golden_config({{"plate_validate_state_code", true},
                                        {"plate_one_digit_district", true},
                                        {"plate_one_digit_district_states", "DL, HR"}});
  EXPECT_TRUE(sentinel::alpr::PlateRules(with_hr).resolve("HR1A1234")) << "configurable list";
}

TEST(PlateRules, WithoutTheStateCheckAnyTwoLettersPass) {
  const auto cfg = sentinel::testing::golden_config({{"plate_validate_state_code", false}});
  EXPECT_TRUE(sentinel::alpr::PlateRules(cfg).resolve("RP33F7999"));
}
