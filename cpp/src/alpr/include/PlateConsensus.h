#pragma once
// A plate for a vehicle whose OCR reads never repeat exactly. Reported case (one car, 9 sharp
// reads): AP39X3636, AP39XX3636, CAP9HX..., APA9HK... No string was read twice, so the exact vote
// (PlateVoter) never locked, although every character of the true plate AP39HX3636 was read
// correctly several times.
//
// choose() looks for the valid plate closest to all stored reads (a median string):
//   1. candidates: each read's own plate reading (PlateRules: positional fixes, trimming), and the
//      character-by-character agreement of all reads aligned to each read in turn (edit-distance
//      alignment: substitutions, missing and extra characters), also through PlateRules;
//   2. cost of a candidate: the reads' OCR confidence x their edit distance to it, each distance
//      capped at kConsensusDistanceCap so one garbage read cannot outweigh the rest;
//   3. the cheapest candidate is returned with the runner-up's cost and its supporting reads.
//
// consensus_lockable() decides whether the choice may lock. A median string cannot tell a
// consistent misread from noise (measured: a car read ...2586 on most frames for ...2588 locked the
// misread by consensus while the exact vote, given time, locked it right), so the rules make the
// consensus at least as demanding as the exact vote and only a tie-breaker for a stalled one.
// Fixed-size storage of short strings: adding a read never allocates.

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "Config.h"
#include "PlateText.h"

namespace sentinel::alpr {

inline constexpr std::size_t kConsensusReads = 16;     // most recent reads kept per vehicle
inline constexpr std::size_t kConsensusMinLength = 6;  // shorter reads carry too little
inline constexpr std::size_t kConsensusMaxLength =
    14;                                          // longer ones are not a plate (and stay SSO)
inline constexpr int kConsensusDistanceCap = 4;  // a read this far away counts as noise
inline constexpr int kConsensusNearEdits = 1;    // a read this close nearly read the plate itself

class PlateConsensus {
 public:
  struct Choice {
    std::string plate;
    double cost{0.0};            // confidence-weighted (capped) edit distance of all reads to it
    bool has_runner_up{false};   // false: it was the only candidate
    double runner_up_cost{0.0};  // the next-best candidate's cost (when there is one)
    std::size_t supporting{0};   // reads within `max_edits` of the plate
    double supporting_weight{0.0};
    std::size_t near{0};  // reads within kConsensusNearEdits of the plate (the plate, nearly read)
    double near_weight{0.0};
  };

  // Keeps `text` (as cleaned: upper-case letters and digits) with its OCR confidence `weight` and
  // whether it resolved to a valid plate on its own; the oldest read is dropped beyond
  // kConsensusReads. Reads outside the length limits, with other characters, or with a weight <= 0
  // are ignored.
  void add(std::string_view text, double weight, bool valid_plate);

  // The valid plate closest to the stored reads, or nullopt when no candidate is a valid plate.
  [[nodiscard]] std::optional<Choice> choose(const PlateRules& rules, int max_edits) const;

  // How strongly the reads back `plate` character by character: every read is aligned to it, and
  // at each position the share of the reads' confidence that shows that very character is taken.
  // Returns the weakest position's share (0..1). A typo that only some reads made (AP28B2586 among
  // reads of AP29BX2586) has a position below one half. A character that most reads have but the
  // plate lacks (AP39X3636 among reads of AP39HX3636) counts the same way: the share of the reads
  // without an extra character at that place.
  [[nodiscard]] double weakest_agreement(std::string_view plate) const;

  [[nodiscard]] std::size_t size() const noexcept { return count_; }
  // Stored reads that were valid plates on their own: the exact vote's chances so far.
  [[nodiscard]] std::size_t valid_reads() const noexcept;

 private:
  // All stored reads aligned to read `frame`, each position taking its most-weighted character.
  [[nodiscard]] std::string aligned_to(std::size_t frame) const;
  [[nodiscard]] double cost(std::string_view plate) const;

  std::array<std::string, kConsensusReads> texts_{};
  std::array<double, kConsensusReads> weights_{};
  std::array<bool, kConsensusReads> valid_{};
  std::size_t count_{0};
  std::size_t next_{0};
};

// Whether `choice` may lock the vehicle's plate (pure; PlateReader applies it). All of:
//   - the exact vote has stalled: at least PLATE_CONSENSUS_MIN_READS of the stored reads were valid
//     plates on their own, yet none repeated often enough to lock;
//   - the plate was nearly read: at least PLATE_MIN_AGREEING_READS reads are within
//     kConsensusNearEdits of it, with their confidence summing to PLATE_LOCK_SCORE (the exact
//     vote's own bar, with one character of tolerance); a string no read came close to never locks;
//   - at least PLATE_CONSENSUS_MIN_READS reads support it (within the caller's max_edits);
//   - it is clearly the best: its cost is PLATE_CONSENSUS_MARGIN below the runner-up's, or, when it
//     is the only candidate, every stored read supports it.
[[nodiscard]] bool consensus_lockable(const PlateConsensus::Choice& choice,
                                      const PlateConsensus& reads,
                                      const core::AppConfig& cfg) noexcept;

}  // namespace sentinel::alpr
