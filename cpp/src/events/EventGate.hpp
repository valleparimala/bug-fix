#pragma once
// Phase 2: debounced publish decision. Ports the "DEBOUNCED EVENT PUBLISHING GATE" block of
// the callback in demo_paddle.py.

#include "alpr/VehicleState.hpp"
#include "core/Config.hpp"

namespace sentinel::events {

// Decides whether this vehicle's current detection should trigger an event, and records the
// decision on the state: first once the track is mature, then once when a plate is found,
// then optionally on a heartbeat interval.
[[nodiscard]] bool should_publish(alpr::VehicleState& state, bool has_plate, double now,
                                  const core::AppConfig& cfg);

}  // namespace sentinel::events
