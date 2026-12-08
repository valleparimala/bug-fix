#include <gtest/gtest.h>

#include "FrameBudget.h"
#include "GoldenConfig.h"
#include "GoldenData.h"
#include "PipelineStats.h"

using namespace sentinel::pipeline;

TEST(FrameBudget, MatchesPythonFrameDropReason) {
  const auto& variants = sentinel::testing::golden()["frame_budget"];
  ASSERT_EQ(variants.size(), 5U);
  std::size_t drops = 0;
  for (const auto& variant : variants) {
    FrameBudget budget(sentinel::testing::golden_config(variant["config"]));
    std::size_t i = 0;
    for (const auto& s : variant["steps"]) {
      SCOPED_TRACE("config " + variant["config"].dump() + " step " + std::to_string(i++));
      const auto got = budget.drop_reason(s["cam"].get<std::string>(), s["ts"].get<double>(),
                                          s["now"].get<double>());
      if (s["expected"].is_null()) {
        EXPECT_FALSE(got.has_value());
      } else {
        ASSERT_TRUE(got.has_value());
        EXPECT_STREQ(drop_reason_name(*got), s["expected"].get<std::string>().c_str());
        ++drops;
      }
    }
  }
  EXPECT_GT(drops, 100U);
}

TEST(PipelineStats, FlushesAfterTheIntervalWithCountersAndAverages) {
  PipelineStats stats(1.0);
  EXPECT_FALSE(stats.maybe_flush(100.0, 0).has_value());  // first call starts the window
  stats.count("frames_in");
  stats.count("frames_in");
  stats.count("frames_proc");
  stats.count("drop_lag");
  stats.count("skip_blur");
  { const auto t = stats.timer("ocr"); }
  EXPECT_FALSE(stats.maybe_flush(100.5, 3).has_value());
  const auto line = stats.maybe_flush(102.0, 3);
  ASSERT_TRUE(line.has_value());
  EXPECT_NE(line->find("in=1.0fps"), std::string::npos) << *line;
  EXPECT_NE(line->find("proc=0.5fps"), std::string::npos) << *line;
  EXPECT_NE(line->find("lag=1"), std::string::npos) << *line;
  EXPECT_NE(line->find("tracks=3"), std::string::npos) << *line;
  EXPECT_NE(line->find("blur=1"), std::string::npos) << *line;
  EXPECT_NE(line->find("ocr=1"), std::string::npos) << *line;
  EXPECT_EQ(stats.counter("frames_in"), 0) << "a new window starts after the flush";
}

TEST(PipelineStats, ZeroIntervalDisablesTheLine) {
  PipelineStats stats(0.0);
  EXPECT_FALSE(stats.maybe_flush(1.0, 0).has_value());
  EXPECT_FALSE(stats.maybe_flush(500.0, 0).has_value());
}

TEST(FrameBudget, LagBoundaryIsExclusive) {
  FrameBudget budget(sentinel::testing::golden_config({{"max_frame_lag_sec", 2.0}}));
  EXPECT_FALSE(budget.drop_reason("cam", 8.0, 10.0).has_value())
      << "exactly the limit still passes";
  EXPECT_TRUE(budget.drop_reason("cam", 7.9, 10.0).has_value());
}
