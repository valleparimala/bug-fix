#include "VehicleLog.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

#include "ParkedDetector.h"
#include "PlateStatus.h"

namespace sentinel::pipeline {

std::string two_decimals(double value) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(2) << value;
  return out.str();
}

std::string_view vehicle_plate_status(const alpr::VehicleState& state,
                                      const core::AppConfig& config) noexcept {
  const bool settled = state.plates.locked().has_value() && !state.plates.needs_reverify();
  if (alpr::ParkedDetector(config).gave_up(state.parking, settled)) {
    return "gave_up";
  }
  return alpr::plate_status_name(alpr::plate_status(state.plates));
}

core::LogFields vehicle_log_fields(const alpr::VehicleState& state, const core::AppConfig& config) {
  const alpr::PlateVoter& plates = state.plates;
  // The plate the line is about: the locked one, else the vote leader.
  const alpr::PlateVote* shown = alpr::leading_vote(plates);
  if (plates.locked()) {
    const auto& candidates = plates.candidates();
    const auto it =
        std::find_if(candidates.begin(), candidates.end(),
                     [&](const alpr::PlateVote& v) { return v.plate == *plates.locked(); });
    shown = it != candidates.end() ? &*it : nullptr;
  }
  const std::string plate = plates.locked().value_or(shown != nullptr ? shown->plate : "-");

  core::LogFields fields = {{"camera", state.camera_id},
                            {"vehicle", state.stable_id},
                            {"track", std::to_string(state.track_id)},
                            {"class", state.final_category},
                            {"plate", plate},
                            {"plate_status", std::string(vehicle_plate_status(state, config))}};
  if (shown != nullptr) {
    fields.emplace_back("score",
                        two_decimals(shown->score) + "/" + two_decimals(config.plate_lock_score));
    fields.emplace_back("votes", std::to_string(shown->count) + "/" +
                                     std::to_string(config.plate_min_agreeing_reads));
  }
  fields.emplace_back("reads", std::to_string(state.ocr_reads));
  return fields;
}

}  // namespace sentinel::pipeline
