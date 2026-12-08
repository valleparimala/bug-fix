#pragma once
// How far a vehicle's plate vote has got, in words a log reader understands: no usable read yet,
// reads collected but not locked, locked, or locked but being re-checked after a track stitch.
// Pure functions over PlateVoter: used for log lines and the event's per-vehicle status.

#include <cstdint>
#include <string_view>

#include "PlateVoter.h"

namespace sentinel::alpr {

enum class PlateStatus : std::uint8_t { kNone, kVoting, kLocked, kReverify };

[[nodiscard]] PlateStatus plate_status(const PlateVoter& plates) noexcept;

// "none", "voting", "locked", "reverify".
[[nodiscard]] std::string_view plate_status_name(PlateStatus status) noexcept;

// The candidate with the highest vote score (the first one on a tie, as the lock decision picks);
// nullptr when no read has counted yet. Valid until the voter is next changed.
[[nodiscard]] const PlateVote* leading_vote(const PlateVoter& plates) noexcept;

}  // namespace sentinel::alpr
