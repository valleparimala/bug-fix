#include <gtest/gtest.h>

#include <stdexcept>

#include "Geometry.h"
#include "GoldenData.h"

using sentinel::vision::Box;

TEST(Geometry, IouMatchesPython) {
  const auto& cases = sentinel::testing::golden()["iou"];
  ASSERT_GT(cases.size(), 100U);
  for (std::size_t i = 0; i < cases.size(); ++i) {
    SCOPED_TRACE("case " + std::to_string(i));
    const auto& a = cases[i]["a"];
    const auto& b = cases[i]["b"];
    const Box ba{a[0], a[1], a[2], a[3]};
    const Box bb{b[0], b[1], b[2], b[3]};
    EXPECT_NEAR(sentinel::vision::iou(ba, bb), cases[i]["expected"].get<double>(), 1e-12);
  }
}

TEST(Geometry, PercentageMatchesPython) {
  const auto& cases = sentinel::testing::golden()["pct"];
  ASSERT_GT(cases.size(), 100U);
  for (std::size_t i = 0; i < cases.size(); ++i) {
    SCOPED_TRACE("case " + std::to_string(i));
    const auto& in = cases[i]["in"];
    const auto got = sentinel::vision::to_percentage(in[0], in[1], in[2], in[3], in[4], in[5]);
    EXPECT_EQ(got.x, cases[i]["expected"][0].get<int>());
    EXPECT_EQ(got.y, cases[i]["expected"][1].get<int>());
    EXPECT_EQ(got.w, cases[i]["expected"][2].get<int>());
    EXPECT_EQ(got.h, cases[i]["expected"][3].get<int>());
  }
}

TEST(Geometry, PercentageRejectsEmptyFrame) {
  EXPECT_THROW(static_cast<void>(sentinel::vision::to_percentage(0, 100, 0, 0, 1, 1)),
               std::invalid_argument);
  EXPECT_THROW(static_cast<void>(sentinel::vision::to_percentage(100, -1, 0, 0, 1, 1)),
               std::invalid_argument);
}
