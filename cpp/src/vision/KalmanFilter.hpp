#pragma once
// Phase 3: constant-velocity Kalman filter for (cx, cy, aspect, height) boxes.
// Port of supervision/tracker/byte_tracker/kalman_filter.py (ByteTrack's filter).

#include <array>

namespace sentinel::vision {

struct KalmanState {
  std::array<double, 8> mean{};         // x, y, a, h, vx, vy, va, vh
  std::array<double, 64> covariance{};  // 8x8 row-major
};

class KalmanFilter {
 public:
  // New state from a measurement (x, y, a, h); velocities start at zero.
  [[nodiscard]] KalmanState initiate(const std::array<double, 4>& measurement) const;

  // Prediction step (the vectorised `multi_predict` in the reference, applied per track).
  void predict(KalmanState& state) const;

  // Correction step with measurement (x, y, a, h).
  void update(KalmanState& state, const std::array<double, 4>& measurement) const;

 private:
  static constexpr double kStdWeightPosition = 1.0 / 20;
  static constexpr double kStdWeightVelocity = 1.0 / 160;
};

}  // namespace sentinel::vision
