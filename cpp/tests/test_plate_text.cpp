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
