#pragma once
// Plate voting. Ports `get_smoothed_plate` and its stitch re-verification (state lived in
// VehicleState in Python).

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Config.h"

namespace sentinel::alpr {

struct PlateVote {
  std::string plate;
  double score{0.0};
  int count{0};
};

// Accumulates weighted reads per valid plate string and locks the winner once its score reaches
// PLATE_LOCK_SCORE with at least PLATE_MIN_AGREEING_READS reads. With PLATE_RELOCK_RATIO > 0 a
// challenger can replace the lock; after a track stitch onto a locked vehicle the new track's own
// reads must confirm the plate (PLATE_STITCH_SPLIT_ON_PLATE_CONFLICT), otherwise the track is split
// off.
class PlateVoter {
 public:
  struct Outcome {
    std::optional<std::string> locked;  // the locked plate after this submit, if any
    bool relocked{false};               // the lock moved to another plate: re-publish
  };

  // `plate` empty = no usable read this frame (the lock check still runs). `weight` is the vote
  // weight of the read (OCR confidence x edit penalty).
  Outcome submit(const std::optional<std::string>& plate, double weight,
                 const core::AppConfig& cfg);

  // Locks `plate` that the character-level agreement of the reads produced (PlateConsensus) when no
  // exact vote got there. Its candidate entry gets the supporting reads' `weight` and `reads`, so
  // the logs and a later relock see the vote behind it. Does nothing when a plate is already
  // locked.
  void lock_by_consensus(const std::string& plate, double weight, int reads);

  // Called when a new tracker id was stitched onto this (locked) vehicle.
  void begin_reverify(double now);
  // The reads of the stitched track disagree with the lock: caller splits it off.
  [[nodiscard]] bool split_pending() const noexcept { return split_pending_; }
  [[nodiscard]] double stitched_at() const noexcept { return stitched_at_; }
  [[nodiscard]] bool needs_reverify() const noexcept { return needs_reverify_; }
  // Moves the stitched track's reads into a fresh voter (the new vehicle) and clears this one's
  // re-verification state. This voter keeps its lock.
  [[nodiscard]] PlateVoter detach_stitched();

  [[nodiscard]] const std::optional<std::string>& locked() const noexcept { return locked_; }
  [[nodiscard]] const std::vector<PlateVote>& candidates() const noexcept { return candidates_; }
  [[nodiscard]] const std::vector<PlateVote>& stitch_candidates() const noexcept {
    return stitch_candidates_;
  }

 private:
  // Insertion-ordered so ties resolve to the earliest candidate, as Python dicts do.
  std::vector<PlateVote> candidates_;
  std::vector<PlateVote> stitch_candidates_;
  std::optional<std::string> locked_;
  bool needs_reverify_{false};
  bool split_pending_{false};
  double stitched_at_{0.0};
};

}  // namespace sentinel::alpr
