#include "ParkedDetector.h"

#include <cmath>

#include "VehicleState.h"

namespace sentinel::alpr {

namespace {

// Mean of the valid samples of one coordinate.
double mean(const std::array<double, kParkedSmoothing>& values, std::size_t samples) {
  double sum = 0.0;
  for (std::size_t i = 0; i < samples; ++i) {
    sum += values.at(i);
  }
  return sum / static_cast<double>(samples);
}

void settle(ParkedState& s, double x, double y, double now) {
  s.anchor_x = x;
  s.anchor_y = y;
  s.still_since = now;
}

}  // namespace

ParkedDetector::Change ParkedDetector::update(ParkedState& s, const IntBox& box, int frame_w,
                                              int frame_h, double now) const {
  if (!enabled()) {
    return Change::kNone;
  }
  s.cx.at(s.next) = (static_cast<double>(box.x1) + static_cast<double>(box.x2)) / 2.0;
  s.cy.at(s.next) = (static_cast<double>(box.y1) + static_cast<double>(box.y2)) / 2.0;
  s.next = (s.next + 1) % kParkedSmoothing;
  if (s.samples < kParkedSmoothing) {
    ++s.samples;
  }
  const double x = mean(s.cx, s.samples);
  const double y = mean(s.cy, s.samples);
  if (s.still_since < 0.0) {
    settle(s, x, y, now);
    return Change::kNone;
  }

  const auto fw = static_cast<double>(frame_w);
  const auto fh = static_cast<double>(frame_h);
  const double diag = std::sqrt(fw * fw + fh * fh);
  const double moved = diag > 0.0 ? std::hypot(x - s.anchor_x, y - s.anchor_y) / diag : 0.0;

  if (s.parked) {
    if (moved <= cfg_.parked_resume_move) {
      return Change::kNone;
    }
    s.parked = false;
    s.plate_attempts = 0;
    settle(s, x, y, now);
    return Change::kMoving;
  }
  if (moved > cfg_.parked_max_move) {
    settle(s, x, y, now);  // still moving: settle again from here
    return Change::kNone;
  }
  if (now - s.still_since < cfg_.parked_after_sec) {
    return Change::kNone;
  }
  s.parked = true;
  s.parked_since = now;
  return Change::kParked;
}

bool ParkedDetector::plate_attempt_due(const ParkedState& s, bool plate_locked,
                                       double now) const noexcept {
  if (!s.parked) {
    return true;
  }
  if (plate_locked || gave_up(s, plate_locked)) {
    return false;
  }
  return s.plate_attempts == 0 || now - s.last_plate_attempt >= cfg_.parked_ocr_interval_sec;
}

bool ParkedDetector::gave_up(const ParkedState& s, bool plate_locked) const noexcept {
  return s.parked && !plate_locked && s.plate_attempts >= cfg_.parked_ocr_max_attempts;
}

}  // namespace sentinel::alpr
