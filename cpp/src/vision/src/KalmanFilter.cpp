#include "KalmanFilter.h"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace sentinel::vision {
namespace {

// NOLINTBEGIN(cppcoreguidelines-pro-bounds-constant-array-index): every subscript in this file is a
// loop counter bounded by the extent of the fixed-size std::array it indexes (8x8 and 4x4 filter
// matrices); the results are pinned by the ByteTrack parity tests and the ASan/UBSan runs.
constexpr std::size_t kN = 8;  // state size
constexpr std::size_t kM = 4;  // measurement size

using Cov = std::array<double, kN * kN>;
using Proj = std::array<double, kM * kM>;

double& at(Cov& c, std::size_t r, std::size_t col) { return c[r * kN + col]; }

}  // namespace

KalmanState KalmanFilter::initiate(const std::array<double, 4>& m) {
  KalmanState s;
  for (std::size_t i = 0; i < kM; ++i) {
    s.mean[i] = m[i];
    s.mean[i + kM] = 0.0;
  }
  const double h = m[3];
  const std::array<double, kN> sd = {
      2 * kStdWeightPosition * h,  2 * kStdWeightPosition * h,  1e-2, 2 * kStdWeightPosition * h,
      10 * kStdWeightVelocity * h, 10 * kStdWeightVelocity * h, 1e-5, 10 * kStdWeightVelocity * h};
  for (std::size_t i = 0; i < kN; ++i) {
    at(s.covariance, i, i) = sd[i] * sd[i];
  }
  return s;
}

void KalmanFilter::predict(KalmanState& s) {
  const double h = s.mean[3];
  const std::array<double, kN> sd = {
      kStdWeightPosition * h, kStdWeightPosition * h, 1e-2, kStdWeightPosition * h,
      kStdWeightVelocity * h, kStdWeightVelocity * h, 1e-5, kStdWeightVelocity * h};

  // mean' = F mean with F = I + dt on (i, i + 4)
  for (std::size_t i = 0; i < kM; ++i) {
    s.mean[i] += s.mean[i + kM];
  }

  // P' = F P F^T + Q, evaluated as T = F P, P' = T F^T + Q
  Cov t{};
  for (std::size_t i = 0; i < kN; ++i) {
    for (std::size_t k = 0; k < kN; ++k) {
      at(t, i, k) = at(s.covariance, i, k) + (i < kM ? at(s.covariance, i + kM, k) : 0.0);
    }
  }
  for (std::size_t i = 0; i < kN; ++i) {
    for (std::size_t j = 0; j < kN; ++j) {
      const double sum = at(t, i, j) + (j < kM ? at(t, i, j + kM) : 0.0);
      at(s.covariance, i, j) = sum + (i == j ? sd[i] * sd[i] : 0.0);
    }
  }
}

void KalmanFilter::update(KalmanState& s, const std::array<double, 4>& measurement) {
  // Projected covariance S = H P H^T + R (4x4).
  const double h = s.mean[3];
  const std::array<double, kM> r_std = {kStdWeightPosition * h, kStdWeightPosition * h, 1e-1,
                                        kStdWeightPosition * h};
  Proj S{};
  for (std::size_t i = 0; i < kM; ++i) {
    for (std::size_t j = 0; j < kM; ++j) {
      S[i * kM + j] = at(s.covariance, i, j);
    }
    S[i * kM + i] += r_std[i] * r_std[i];
  }

  // Cholesky factor, S = L L^T.
  Proj L{};
  for (std::size_t i = 0; i < kM; ++i) {
    for (std::size_t j = 0; j <= i; ++j) {
      double sum = S[i * kM + j];
      for (std::size_t k = 0; k < j; ++k) {
        sum -= L[i * kM + k] * L[j * kM + k];
      }
      if (i == j) {
        if (sum <= 0.0) {
          throw std::runtime_error("Kalman: projected covariance not positive definite");
        }
        L[i * kM + i] = std::sqrt(sum);
      } else {
        L[i * kM + j] = sum / L[j * kM + j];
      }
    }
  }

  // Gain K (8x4): for every state row c solve S x = P[c][0..3]^T.
  std::array<double, kN * kM> K{};
  for (std::size_t c = 0; c < kN; ++c) {
    std::array<double, kM> y{};
    for (std::size_t i = 0; i < kM; ++i) {  // forward substitution, L y = b
      double sum = at(s.covariance, c, i);
      for (std::size_t k = 0; k < i; ++k) {
        sum -= L[i * kM + k] * y[k];
      }
      y[i] = sum / L[i * kM + i];
    }
    std::array<double, kM> x{};
    for (std::size_t ii = kM; ii-- > 0;) {  // back substitution, L^T x = y
      double sum = y[ii];
      for (std::size_t k = ii + 1; k < kM; ++k) {
        sum -= L[k * kM + ii] * x[k];
      }
      x[ii] = sum / L[ii * kM + ii];
    }
    for (std::size_t i = 0; i < kM; ++i) {
      K[c * kM + i] = x[i];
    }
  }

  // mean' = mean + K . innovation
  std::array<double, kM> innovation{};
  for (std::size_t i = 0; i < kM; ++i) {
    innovation[i] = measurement[i] - s.mean[i];
  }
  for (std::size_t i = 0; i < kN; ++i) {
    double add = 0.0;
    for (std::size_t j = 0; j < kM; ++j) {
      add += innovation[j] * K[i * kM + j];
    }
    s.mean[i] += add;
  }

  // P' = P - K S K^T
  std::array<double, kN * kM> KS{};
  for (std::size_t i = 0; i < kN; ++i) {
    for (std::size_t j = 0; j < kM; ++j) {
      double sum = 0.0;
      for (std::size_t k = 0; k < kM; ++k) {
        sum += K[i * kM + k] * S[k * kM + j];
      }
      KS[i * kM + j] = sum;
    }
  }
  for (std::size_t i = 0; i < kN; ++i) {
    for (std::size_t j = 0; j < kN; ++j) {
      double sum = 0.0;
      for (std::size_t k = 0; k < kM; ++k) {
        sum += KS[i * kM + k] * K[j * kM + k];
      }
      at(s.covariance, i, j) -= sum;
    }
  }
}

}  // namespace sentinel::vision

// NOLINTEND(cppcoreguidelines-pro-bounds-constant-array-index)
