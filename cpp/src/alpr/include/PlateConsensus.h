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
//   3. the cheapest candidate is returned with the runner-up's cost and its supporting reads. The
//      caller (PlateReader) locks it only with enough support and a clear margin over the
//      runner-up: with few reads two readings are often equally likely, and a wrong lock is
//      permanent.
// Fixed-size storage of short strings: adding a read never allocates.

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "PlateText.h"

namespace sentinel::alpr {

inline constexpr std::size_t kConsensusReads = 16;     // most recent reads kept per vehicle
inline constexpr std::size_t kConsensusMinLength = 6;  // shorter reads carry too little
inline constexpr std::size_t kConsensusMaxLength =
    14;                                          // longer ones are not a plate (and stay SSO)
inline constexpr int kConsensusDistanceCap = 4;  // a read this far away counts as noise

class PlateConsensus {
 public:
  struct Choice {
    std::string plate;
    double cost{0.0};            // confidence-weighted (capped) edit distance of all reads to it
    bool has_runner_up{false};   // false: it was the only candidate
    double runner_up_cost{0.0};  // the next-best candidate's cost (when there is one)
    std::size_t supporting{0};   // reads within `max_edits` of the plate
    double supporting_weight{0.0};
  };

  // Keeps `text` (as cleaned: upper-case letters and digits) with its OCR confidence `weight`; the
  // oldest read is dropped beyond kConsensusReads. Reads outside the length limits, with other
  // characters, or with a weight <= 0 are ignored.
  void add(std::string_view text, double weight);

  // The valid plate closest to the stored reads, or nullopt when no candidate is a valid plate.
  [[nodiscard]] std::optional<Choice> choose(const PlateRules& rules, int max_edits) const;

  [[nodiscard]] std::size_t size() const noexcept { return count_; }

 private:
  // All stored reads aligned to read `frame`, each position taking its most-weighted character.
  [[nodiscard]] std::string aligned_to(std::size_t frame) const;
  [[nodiscard]] double cost(std::string_view plate) const;

  std::array<std::string, kConsensusReads> texts_{};
  std::array<double, kConsensusReads> weights_{};
  std::size_t count_{0};
  std::size_t next_{0};
};

}  // namespace sentinel::alpr
