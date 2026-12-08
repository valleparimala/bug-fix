#pragma once
// Phase 3: rectangular linear assignment (Hungarian / shortest augmenting path) and the
// thresholded wrapper used by ByteTrack (`matching.linear_assignment` in supervision).

#include <cstddef>
#include <utility>
#include <vector>

namespace sentinel::vision {

// Dense row-major matrix that owns its storage.
class Matrix {
 public:
  Matrix() = default;
  Matrix(std::size_t rows, std::size_t cols, double fill = 0.0)
      : rows_(rows), cols_(cols), data_(rows * cols, fill) {}

  [[nodiscard]] std::size_t rows() const noexcept { return rows_; }
  [[nodiscard]] std::size_t cols() const noexcept { return cols_; }
  [[nodiscard]] bool empty() const noexcept { return data_.empty(); }
  double& at(std::size_t r, std::size_t c) { return data_[r * cols_ + c]; }
  [[nodiscard]] double at(std::size_t r, std::size_t c) const { return data_[r * cols_ + c]; }

 private:
  std::size_t rows_{0};
  std::size_t cols_{0};
  std::vector<double> data_;
};

using IndexPair = std::pair<std::size_t, std::size_t>;

// Minimum-cost assignment of min(rows, cols) pairs, sorted by row (like scipy's
// linear_sum_assignment). Equal-cost alternatives may be resolved differently than scipy.
[[nodiscard]] std::vector<IndexPair> linear_sum_assignment(const Matrix& cost);

struct AssignmentResult {
  std::vector<IndexPair> matches;           // (row, col), sorted by row
  std::vector<std::size_t> unmatched_rows;  // ascending
  std::vector<std::size_t> unmatched_cols;  // ascending
};

// Costs above `thresh` are clamped to thresh + 1e-4 (so they can never beat a valid pair),
// then pairs with cost <= thresh are kept.
[[nodiscard]] AssignmentResult linear_assignment(Matrix cost, double thresh);

}  // namespace sentinel::vision
