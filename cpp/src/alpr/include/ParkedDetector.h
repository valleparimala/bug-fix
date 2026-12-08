#pragma once
// Decides when a tracked vehicle is parked and when it moves again, so the pipeline can stop
// spending plate reads and events on a vehicle that is just standing there.
//
// The box centre is averaged over the last kParkedSmoothing observations (about 1 s at 5 fps) so
// detector jitter does not count as movement. A vehicle is parked once the smoothed centre has
// stayed for PARKED_AFTER_SEC within a tolerance of where it settled: PARKED_MAX_MOVE of the frame
// diagonal or PARKED_MAX_MOVE_BOX of the vehicle's own box diagonal, whichever is larger. It is
// moving again once it is further than PARKED_RESUME_MOVE of the frame / PARKED_RESUME_MOVE_BOX of
// its box from there. The box share matters for big vehicles close to the camera: people and cars
// passing in front shift their box by many pixels although they stand still. The gap between the
// two thresholds stops the state from flickering. PARKED_AFTER_SEC = 0: never parked (feature off).

#include <array>
#include <cstddef>
#include <cstdint>

#include "Config.h"

namespace sentinel::alpr {

struct IntBox;

inline constexpr std::size_t kParkedSmoothing = 5;

// Per-vehicle parking state (lives in VehicleState). Fixed size: updating it never allocates.
struct ParkedState {
  std::array<double, kParkedSmoothing> cx{};
  std::array<double, kParkedSmoothing> cy{};
  std::size_t samples{0};  // valid entries in cx / cy (up to kParkedSmoothing)
  std::size_t next{0};     // ring position of the next sample
  double anchor_x{0.0};    // smoothed centre where the vehicle settled
  double anchor_y{0.0};
  double anchor_size{0.0};   // box diagonal (px) when it settled: the box-relative tolerances
  double still_since{-1.0};  // when it settled at the anchor; < 0 = no anchor yet
  bool parked{false};
  double parked_since{0.0};
  // Plate attempts spent while parked (reset when it moves again) and when the last one was.
  int plate_attempts{0};
  double last_plate_attempt{0.0};
};

class ParkedDetector {
 public:
  enum class Change : std::uint8_t { kNone, kParked, kMoving };

  // `cfg` must outlive the detector.
  explicit ParkedDetector(const core::AppConfig& cfg) noexcept : cfg_(cfg) {}

  // Records the vehicle's box at `now` and reports whether it has just become parked or just
  // started moving again.
  Change update(ParkedState& s, const IntBox& box, int frame_w, int frame_h, double now) const;

  // While parked: whether a plate attempt is allowed now (an unlocked plate gets
  // PARKED_OCR_MAX_ATTEMPTS attempts, PARKED_OCR_INTERVAL_SEC apart; a locked one none). Always
  // true for a vehicle that is not parked.
  [[nodiscard]] bool plate_attempt_due(const ParkedState& s, bool plate_locked,
                                       double now) const noexcept;

  // An unlocked vehicle that has used every parked plate attempt.
  [[nodiscard]] bool gave_up(const ParkedState& s, bool plate_locked) const noexcept;

  [[nodiscard]] bool enabled() const noexcept { return cfg_.parked_after_sec > 0.0; }

 private:
  const core::AppConfig& cfg_;
};

}  // namespace sentinel::alpr
