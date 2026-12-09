#include "EventGate.h"

namespace sentinel::events {

bool should_publish(alpr::VehicleState& state,
                    bool has_plate,
                    double now,
                    const core::AppConfig& cfg) {

  const double time_alive = now - state.first_seen;

  // Detect a new or improved OCR candidate.
  const bool candidate_changed =
      !has_plate &&
      !state.ocr_candidate.empty() &&
      (state.ocr_candidate != state.published_ocr_candidate ||
       state.ocr_candidate_confidence >=
           state.published_ocr_candidate_confidence + 0.05);

  // Publish the initial mature vehicle event.
  if (time_alive >= cfg.new_track_maturity_sec &&
      !state.published_initial) {

    state.published_initial = true;
    state.has_plate = has_plate;
    state.last_published = now;

    state.published_ocr_candidate =
        state.ocr_candidate;

    state.published_ocr_candidate_confidence =
        state.ocr_candidate_confidence;

    return true;
  }

  // Immediately publish a confirmed number plate.
  if (has_plate && !state.has_plate) {

    state.has_plate = true;
    state.last_published = now;

    return true;
  }

  // Automatically publish new or improved OCR candidates.
  if (state.published_initial && candidate_changed) {

    state.published_ocr_candidate =
        state.ocr_candidate;

    state.published_ocr_candidate_confidence =
        state.ocr_candidate_confidence;

    state.last_published = now;

    return true;
  }

  // Preserve the existing heartbeat behaviour.
  const double heartbeat =
      state.parking.parked &&
              cfg.parked_heartbeat_seconds > 0.0
          ? cfg.parked_heartbeat_seconds
          : cfg.event_heartbeat_seconds;

  if (heartbeat > 0.0 &&
      (now - state.last_published) > heartbeat) {

    state.last_published = now;

    state.published_ocr_candidate =
        state.ocr_candidate;

    state.published_ocr_candidate_confidence =
        state.ocr_candidate_confidence;

    return true;
  }

  return false;
}

}  // namespace sentinel::events
