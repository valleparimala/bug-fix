#include <gtest/gtest.h>

#include <stdexcept>

#include "MulticlassNms.h"

using sentinel::vision::multiclass_nms;
using sentinel::vision::MulticlassNmsParams;

TEST(MulticlassNms, SuppressesOverlapsWithinAClassOnly) {
  // two near-identical boxes; the same pair scored under two different classes
  const std::vector<float> boxes = {0, 0, 100, 100, 2, 2, 102, 102, 300, 300, 400, 400};
  const std::vector<float> scores = {0.9F, 0.8F, 0.0F,   // class 0: boxes 0 and 1 overlap
                                     0.0F, 0.7F, 0.6F};  // class 1: box 1 and box 2
  const auto out = multiclass_nms(boxes, scores, 3, 2);
  ASSERT_EQ(out.size(), 3U);
  EXPECT_EQ(out[0].cls, 0);
  EXPECT_NEAR(out[0].score, 0.9, 1e-6);  // class 0 keeps box 0, drops box 1
  EXPECT_EQ(out[1].cls, 1);              // class 1 is independent: its box 1 survives
  EXPECT_NEAR(out[1].score, 0.7, 1e-6);
  EXPECT_EQ(out[2].cls, 1);
  EXPECT_NEAR(out[2].score, 0.6, 1e-6);
}

TEST(MulticlassNms, AppliesScoreThresholdAndTopK) {
  std::vector<float> boxes;
  std::vector<float> scores;
  for (int i = 0; i < 10; ++i) {  // ten disjoint boxes, descending scores 0.99 .. 0.9
    boxes.insert(boxes.end(), {static_cast<float>(i * 20), 0, static_cast<float>(i * 20 + 10), 10});
    scores.push_back(0.99F - 0.01F * static_cast<float>(i));
  }
  MulticlassNmsParams p;
  p.keep_top_k = 4;
  const auto top = multiclass_nms(boxes, scores, 10, 1, p);
  ASSERT_EQ(top.size(), 4U);
  EXPECT_NEAR(top[0].score, 0.99, 1e-6);
  EXPECT_NEAR(top[3].score, 0.96, 1e-6);

  MulticlassNmsParams strict;
  strict.score_threshold = 0.955;  // keeps 0.99, 0.98, 0.97, 0.96
  EXPECT_EQ(multiclass_nms(boxes, scores, 10, 1, strict).size(), 4U);
}

TEST(MulticlassNms, IouEqualToThresholdIsKept) {
  // IoU exactly 1/3: kept when threshold is 1/3 (suppression needs strictly greater).
  const std::vector<float> boxes = {0, 0, 2, 1, 1, 0, 3, 1};
  const std::vector<float> scores = {0.9F, 0.8F};
  MulticlassNmsParams p;
  p.iou_threshold = 1.0 / 3.0;
  EXPECT_EQ(multiclass_nms(boxes, scores, 2, 1, p).size(), 2U);
  p.iou_threshold = 1.0 / 3.0 - 1e-6;
  EXPECT_EQ(multiclass_nms(boxes, scores, 2, 1, p).size(), 1U);
}

TEST(MulticlassNms, NormalisesSwappedCorners) {
  const std::vector<float> boxes = {50, 60, 10, 20};  // x2 < x1, y2 < y1
  const auto out = multiclass_nms(boxes, {0.8F}, 1, 1);
  ASSERT_EQ(out.size(), 1U);
  EXPECT_EQ(out[0].box.x1, 10);
  EXPECT_EQ(out[0].box.y2, 60);
}

TEST(MulticlassNms, RejectsMismatchedBuffers) {
  EXPECT_THROW(static_cast<void>(multiclass_nms({0, 0, 1, 1}, {0.5F, 0.5F}, 1, 1)),
               std::invalid_argument);
}

TEST(MulticlassNms, EmptyInputGivesNoDetections) {
  EXPECT_TRUE(multiclass_nms({}, {}, 0, 3).empty());
}
