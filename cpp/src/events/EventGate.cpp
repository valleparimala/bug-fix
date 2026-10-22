#include "events/EventGate.hpp"

namespace sentinel::events {

bool should_publish(alpr::VehicleState& state, bool has_plate, double now,
                    const core::AppConfig& cfg) {
  const double time_alive = now - state.first_seen;

  if (time_alive >= cfg.new_track_maturity_sec && !state.published_initial) {
    state.published_initial = true;
    state.has_plate = has_plate;
    state.last_published = now;
    return true;
  }
  if (has_plate && !state.has_plate) {
    state.has_plate = true;
    state.last_published = now;
    return true;
  }
  if (cfg.event_heartbeat_seconds > 0.0 &&
      (now - state.last_published) > cfg.event_heartbeat_seconds) {
    state.last_published = now;
    return true;
  }
  return false;
}

}  // namespace sentinel::events
