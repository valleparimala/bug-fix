#pragma once
// Log fields that describe one vehicle and its plate vote, shared by every line that talks about a
// vehicle (plate status, plate locked, vehicle left), so they read alike and grep alike:
//
//   camera=gate1 vehicle=gate1_3c9e0a7b track=12 class=car plate=MH12AB1234 plate_status=voting
//   score=0.45/0.80 votes=1/2 reads=3
//
// plate is the locked plate, else the leading candidate, else "-". score and votes are the shown
// plate's vote against what a lock needs (PLATE_LOCK_SCORE, PLATE_MIN_AGREEING_READS); reads counts
// every OCR attempt on the vehicle. Built only when a line is written, never per frame.

#include <string>
#include <string_view>

#include "Config.h"
#include "Log.h"
#include "VehicleState.h"

namespace sentinel::pipeline {

[[nodiscard]] core::LogFields vehicle_log_fields(const alpr::VehicleState& state,
                                                 const core::AppConfig& config);

// The vote's status (PlateStatus.h), or "gave_up" for a parked vehicle that used every parked plate
// attempt without a lock.
[[nodiscard]] std::string_view vehicle_plate_status(const alpr::VehicleState& state,
                                                    const core::AppConfig& config) noexcept;

// `value` with two decimals ("0.45"): scores and confidences in log lines.
[[nodiscard]] std::string two_decimals(double value);

}  // namespace sentinel::pipeline
