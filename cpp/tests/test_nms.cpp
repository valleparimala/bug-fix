#include <gtest/gtest.h>

#include <stdexcept>

#include "GoldenData.h"
#include "Nms.h"

using sentinel::vision::Detection;

namespace {
std::vector<Detection> to_detections(const nlohmann::json& c) {
  std::vector<Detection> dets;
  for (std::size_t i = 0; i < c["boxes"].size(); ++i) {
    const auto& b = c["boxes"][i];
    dets.push_back({{b[0], b[1], b[2], b[3]}, c["conf"][i].get<double>(), c["cls"][i].get<int>()});
  }
  return dets;
}
std::vector<std::size_t> to_indices(const nlohmann::json& j) {
  std::vector<std::size_t> v;
  for (const auto& x : j) v.push_back(x.get<std::size_t>());
  return v;
}
}  // namespace

TEST(Nms, MatchesSupervisionOnGoldenCases) {
  const auto& cases = sentinel::testing::golden()["nms"];
  ASSERT_GT(cases.size(), 100U);
  std::size_t suppressed = 0;
  for (std::size_t i = 0; i < cases.size(); ++i) {
    SCOPED_TRACE("case " + std::to_string(i));
    const auto dets = to_detections(cases[i]);
    const auto kept = sentinel::vision::nms_class_agnostic(dets, 0.3);
    EXPECT_EQ(kept, to_indices(cases[i]["kept"]));
    EXPECT_EQ(sentinel::vision::filter_min_size(dets, kept, cases[i]["min_w"].get<double>(),
                                                cases[i]["min_h"].get<double>()),
              to_indices(cases[i]["gated"]));
    if (kept.size() < dets.size()) ++suppressed;
  }
  EXPECT_GT(suppressed, 50U) << "golden set must include real suppression";
}

TEST(Nms, SuppressesOnlyStrictlyAboveThreshold) {
  // Boxes with IoU exactly 1/3 (intersection 1, union 3).
  const std::vector<Detection> dets = {{{0, 0, 2, 1}, 0.9, 1}, {{1, 0, 3, 1}, 0.8, 1}};
  const double third = 1.0 / 3.0;
  EXPECT_EQ(sentinel::vision::nms_class_agnostic(dets, third).size(), 2U)
      << "IoU == threshold keeps both";
  EXPECT_EQ(sentinel::vision::nms_class_agnostic(dets, third - 1e-9).size(), 1U);
}

TEST(Nms, KeepsHighestConfidenceOfAnOverlappingPair) {
  const std::vector<Detection> dets = {{{0, 0, 100, 100}, 0.6, 1}, {{2, 2, 102, 102}, 0.9, 2}};
  const auto kept = sentinel::vision::nms_class_agnostic(dets, 0.3);
  ASSERT_EQ(kept.size(), 1U);
  EXPECT_EQ(kept[0], 1U) << "class-agnostic: the 0.9 box wins regardless of class";
}

TEST(Nms, RejectsBadThreshold) {
  EXPECT_THROW(static_cast<void>(sentinel::vision::nms_class_agnostic({}, 1.5)),
               std::invalid_argument);
  EXPECT_TRUE(sentinel::vision::nms_class_agnostic({}, 0.3).empty());
}
