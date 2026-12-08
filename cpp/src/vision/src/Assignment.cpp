#include "Assignment.h"

#include <algorithm>
#include <limits>
#include <numeric>

namespace sentinel::vision {
namespace {

// Hungarian algorithm (potentials + shortest augmenting paths), requires rows <= cols.
// Returns for each row the assigned column.
std::vector<std::size_t> solve_wide(const Matrix& a) {
  const std::size_t n = a.rows();
  const std::size_t m = a.cols();
  constexpr double kInf = std::numeric_limits<double>::infinity();

  // 1-based working arrays, index 0 is a sentinel.
  std::vector<double> u(n + 1, 0.0);
  std::vector<double> v(m + 1, 0.0);
  std::vector<std::size_t> p(m + 1, 0);    // p[j] = row matched to column j
  std::vector<std::size_t> way(m + 1, 0);  // augmenting path back-pointers

  for (std::size_t i = 1; i <= n; ++i) {
    p[0] = i;
    std::size_t j0 = 0;
    std::vector<double> minv(m + 1, kInf);
    std::vector<bool> used(m + 1, false);
    do {
      used[j0] = true;
      const std::size_t i0 = p[j0];
      double delta = kInf;
      std::size_t j1 = 0;
      for (std::size_t j = 1; j <= m; ++j) {
        if (used[j]) {
          continue;
        }
        const double cur = a.at(i0 - 1, j - 1) - u[i0] - v[j];
        if (cur < minv[j]) {
          minv[j] = cur;
          way[j] = j0;
        }
        if (minv[j] < delta) {
          delta = minv[j];
          j1 = j;
        }
      }
      for (std::size_t j = 0; j <= m; ++j) {
        if (used[j]) {
          u[p[j]] += delta;
          v[j] -= delta;
        } else {
          minv[j] -= delta;
        }
      }
      j0 = j1;
    } while (p[j0] != 0);
    do {
      const std::size_t j1 = way[j0];
      p[j0] = p[j1];
      j0 = j1;
    } while (j0 != 0);
  }

  std::vector<std::size_t> row_to_col(n, 0);
  for (std::size_t j = 1; j <= m; ++j) {
    if (p[j] != 0) {
      row_to_col[p[j] - 1] = j - 1;
    }
  }
  return row_to_col;
}

}  // namespace

std::vector<IndexPair> linear_sum_assignment(const Matrix& cost) {
  std::vector<IndexPair> pairs;
  if (cost.empty()) {
    return pairs;
  }

  if (cost.rows() <= cost.cols()) {
    const auto row_to_col = solve_wide(cost);
    for (std::size_t r = 0; r < row_to_col.size(); ++r) {
      pairs.emplace_back(r, row_to_col[r]);
    }
  } else {
    Matrix t(cost.cols(), cost.rows());
    for (std::size_t r = 0; r < cost.rows(); ++r) {
      for (std::size_t c = 0; c < cost.cols(); ++c) {
        t.at(c, r) = cost.at(r, c);
      }
    }
    const auto col_to_row = solve_wide(t);
    for (std::size_t c = 0; c < col_to_row.size(); ++c) {
      pairs.emplace_back(col_to_row[c], c);
    }
  }
  std::sort(pairs.begin(), pairs.end());
  return pairs;
}

AssignmentResult linear_assignment(Matrix cost, double thresh) {
  AssignmentResult out;
  if (cost.empty()) {
    out.unmatched_rows.resize(cost.rows());
    std::iota(out.unmatched_rows.begin(), out.unmatched_rows.end(), std::size_t{0});
    out.unmatched_cols.resize(cost.cols());
    std::iota(out.unmatched_cols.begin(), out.unmatched_cols.end(), std::size_t{0});
    return out;
  }

  for (std::size_t r = 0; r < cost.rows(); ++r) {
    for (std::size_t c = 0; c < cost.cols(); ++c) {
      if (cost.at(r, c) > thresh) {
        cost.at(r, c) = thresh + 1e-4;
      }
    }
  }

  std::vector<bool> row_used(cost.rows(), false);
  std::vector<bool> col_used(cost.cols(), false);
  for (const auto& [r, c] : linear_sum_assignment(cost)) {
    if (cost.at(r, c) <= thresh) {
      out.matches.emplace_back(r, c);
      row_used[r] = true;
      col_used[c] = true;
    }
  }
  for (std::size_t r = 0; r < cost.rows(); ++r) {
    if (!row_used[r]) {
      out.unmatched_rows.push_back(r);
    }
  }
  for (std::size_t c = 0; c < cost.cols(); ++c) {
    if (!col_used[c]) {
      out.unmatched_cols.push_back(c);
    }
  }
  return out;
}

}  // namespace sentinel::vision
