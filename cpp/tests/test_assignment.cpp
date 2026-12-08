#include <gtest/gtest.h>

#include <algorithm>
#include <numeric>

#include "Assignment.h"
#include "GoldenData.h"

using sentinel::vision::Matrix;

namespace {
Matrix to_matrix(const nlohmann::json& rows) {
  const std::size_t r = rows.size();
  const std::size_t c = rows[0].size();
  Matrix m(r, c);
  for (std::size_t i = 0; i < r; ++i) {
    for (std::size_t j = 0; j < c; ++j) m.at(i, j) = rows[i][j].get<double>();
  }
  return m;
}
std::vector<sentinel::vision::IndexPair> to_pairs(const nlohmann::json& j) {
  std::vector<sentinel::vision::IndexPair> v;
  for (const auto& p : j) v.emplace_back(p[0].get<std::size_t>(), p[1].get<std::size_t>());
  return v;
}
std::vector<std::size_t> to_indices(const nlohmann::json& j) {
  std::vector<std::size_t> v;
  for (const auto& x : j) v.push_back(x.get<std::size_t>());
  return v;
}
}  // namespace

TEST(Assignment, MatchesScipyAndSupervision) {
  const auto& cases = sentinel::testing::golden()["assignment"];
  ASSERT_GT(cases.size(), 100U);
  for (std::size_t i = 0; i < cases.size(); ++i) {
    SCOPED_TRACE("case " + std::to_string(i));
    const Matrix cost = to_matrix(cases[i]["cost"]);
    EXPECT_EQ(sentinel::vision::linear_sum_assignment(cost), to_pairs(cases[i]["lsa"]));

    const auto got = sentinel::vision::linear_assignment(cost, cases[i]["thresh"].get<double>());
    EXPECT_EQ(got.matches, to_pairs(cases[i]["matches"]));
    EXPECT_EQ(got.unmatched_rows, to_indices(cases[i]["unmatched_rows"]));
    EXPECT_EQ(got.unmatched_cols, to_indices(cases[i]["unmatched_cols"]));
  }
}

TEST(Assignment, EmptyMatrixReportsEverythingUnmatched) {
  const auto got = sentinel::vision::linear_assignment(Matrix(3, 0), 0.5);
  EXPECT_TRUE(got.matches.empty());
  EXPECT_EQ(got.unmatched_rows, (std::vector<std::size_t>{0, 1, 2}));
  EXPECT_TRUE(got.unmatched_cols.empty());
}

TEST(Assignment, PicksGlobalMinimumNotGreedy) {
  Matrix m(2, 2);
  m.at(0, 0) = 0.1;  // greedy would take (0,0) then be forced into the bad (1,1)
  m.at(0, 1) = 0.2;
  m.at(1, 0) = 0.2;
  m.at(1, 1) = 0.9;
  const auto pairs = sentinel::vision::linear_sum_assignment(m);
  ASSERT_EQ(pairs.size(), 2U);
  EXPECT_EQ(pairs[0], (sentinel::vision::IndexPair{0, 1}));
  EXPECT_EQ(pairs[1], (sentinel::vision::IndexPair{1, 0}));
}
