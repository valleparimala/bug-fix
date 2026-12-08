#include "PlateStatus.h"

namespace sentinel::alpr {

PlateStatus plate_status(const PlateVoter& plates) noexcept {
  if (plates.locked()) {
    return plates.needs_reverify() ? PlateStatus::kReverify : PlateStatus::kLocked;
  }
  return plates.candidates().empty() ? PlateStatus::kNone : PlateStatus::kVoting;
}

std::string_view plate_status_name(PlateStatus status) noexcept {
  switch (status) {
    case PlateStatus::kNone:
      return "none";
    case PlateStatus::kVoting:
      return "voting";
    case PlateStatus::kLocked:
      return "locked";
    case PlateStatus::kReverify:
      return "reverify";
  }
  return "none";
}

const PlateVote* leading_vote(const PlateVoter& plates) noexcept {
  const PlateVote* best = nullptr;
  for (const PlateVote& v : plates.candidates()) {
    if (best == nullptr || v.score > best->score) {
      best = &v;
    }
  }
  return best;
}

}  // namespace sentinel::alpr
