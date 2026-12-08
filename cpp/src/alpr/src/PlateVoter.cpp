#include "PlateVoter.h"

#include <algorithm>
#include <iterator>

#include "PlateText.h"

namespace sentinel::alpr {
namespace {

void add_vote(std::vector<PlateVote>& votes, const std::string& plate, double weight) {
  auto it = std::find_if(votes.begin(), votes.end(),
                         [&](const PlateVote& v) { return v.plate == plate; });
  if (it == votes.end()) {
    votes.push_back({plate, 0.0, 0});
    it = std::prev(votes.end());
  }
  it->score += weight;
  ++it->count;
}

// First maximum wins, as Python's max() over dict keys does.
template <typename Less>
const PlateVote* best_vote(const std::vector<PlateVote>& votes, Less less,
                           const std::string* exclude = nullptr) {
  const PlateVote* best = nullptr;
  for (const PlateVote& v : votes) {
    if (exclude != nullptr && v.plate == *exclude) {
      continue;
    }
    if (best == nullptr || less(*best, v)) {
      best = &v;
    }
  }
  return best;
}

const auto by_score = [](const PlateVote& a, const PlateVote& b) { return a.score < b.score; };
const auto by_count = [](const PlateVote& a, const PlateVote& b) { return a.count < b.count; };

}  // namespace

PlateVoter::Outcome PlateVoter::submit(const std::optional<std::string>& plate, double weight,
                                       const core::AppConfig& cfg) {
  const int min_reads = cfg.plate_min_agreeing_reads;

  // Stitched onto a locked vehicle: this track's own reads must confirm the plate.
  if (needs_reverify_) {
    const std::string locked_plate = locked_.value_or(std::string());
    if (plate) {
      add_vote(stitch_candidates_, *plate, weight);
      const PlateVote* top = best_vote(stitch_candidates_, by_count);
      if (top != nullptr && top->count >= min_reads) {
        if (plate_edit_distance(top->plate, locked_plate) >= cfg.stitch_conflict_min_edits) {
          split_pending_ = true;
        } else {
          needs_reverify_ = false;
          stitch_candidates_.clear();
        }
      }
    }
    return {locked_, false};
  }

  if (locked_ && cfg.plate_relock_ratio <= 0.0) {
    return {locked_, false};
  }

  if (plate) {
    add_vote(candidates_, *plate, weight);
  }

  if (locked_) {
    const auto locked_it = std::find_if(candidates_.begin(), candidates_.end(),
                                        [&](const PlateVote& v) { return v.plate == *locked_; });
    const double locked_score = locked_it != candidates_.end() ? locked_it->score : 0.0;
    const PlateVote* challenger = best_vote(candidates_, by_score, &*locked_);
    if (challenger != nullptr && challenger->count >= min_reads &&
        challenger->score >= cfg.plate_relock_ratio * locked_score) {
      locked_ = challenger->plate;
      return {locked_, true};
    }
    return {locked_, false};
  }

  if (!candidates_.empty()) {
    const PlateVote* best = best_vote(candidates_, by_score);
    if (best->score >= cfg.plate_lock_score && best->count >= min_reads) {
      locked_ = best->plate;
      return {locked_, false};
    }
  }
  return {std::nullopt, false};
}

void PlateVoter::lock_by_consensus(const std::string& plate, double weight, int reads) {
  if (locked_) {
    return;
  }
  auto it = std::find_if(candidates_.begin(), candidates_.end(),
                         [&](const PlateVote& v) { return v.plate == plate; });
  if (it == candidates_.end()) {
    candidates_.push_back({plate, 0.0, 0});
    it = std::prev(candidates_.end());
  }
  it->score = std::max(it->score, weight);
  it->count = std::max(it->count, reads);
  locked_ = plate;
}

void PlateVoter::begin_reverify(double now) {
  needs_reverify_ = true;
  stitch_candidates_.clear();
  stitched_at_ = now;
  split_pending_ = false;
}

PlateVoter PlateVoter::detach_stitched() {
  PlateVoter fresh;
  fresh.candidates_.swap(stitch_candidates_);  // the stitched track's reads move to the new vehicle
  needs_reverify_ = false;
  split_pending_ = false;
  stitch_candidates_.clear();
  return fresh;
}

}  // namespace sentinel::alpr
