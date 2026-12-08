#include "PlateConsensus.h"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace sentinel::alpr {

namespace {

constexpr std::size_t kSymbols = 37;  // 0-9, A-Z, and the gap (the read has nothing here)
constexpr std::size_t kGap = 36;
constexpr std::size_t kNoSymbol = kSymbols;
constexpr std::size_t kMaxCandidates = 2 * kConsensusReads;

using Table = std::array<std::array<int, kConsensusMaxLength + 1>, kConsensusMaxLength + 1>;
using Column = std::array<double, kSymbols>;

std::size_t symbol(char c) noexcept {
  if (c >= '0' && c <= '9') {
    return static_cast<std::size_t>(c - '0');
  }
  if (c >= 'A' && c <= 'Z') {
    return static_cast<std::size_t>(c - 'A') + 10U;
  }
  return kNoSymbol;
}

char character(std::size_t s) noexcept {
  return s < 10U ? static_cast<char>('0' + static_cast<int>(s))
                 : static_cast<char>('A' + static_cast<int>(s - 10U));
}

// Edit-distance table between `a` and `b` (both at most kConsensusMaxLength long).
void fill(std::string_view a, std::string_view b, Table& d) noexcept {
  for (std::size_t i = 0; i <= a.size(); ++i) {
    d.at(i).at(0) = static_cast<int>(i);
  }
  for (std::size_t j = 0; j <= b.size(); ++j) {
    d.at(0).at(j) = static_cast<int>(j);
  }
  for (std::size_t i = 1; i <= a.size(); ++i) {
    for (std::size_t j = 1; j <= b.size(); ++j) {
      const int substitute = d.at(i - 1).at(j - 1) + (a.at(i - 1) == b.at(j - 1) ? 0 : 1);
      d.at(i).at(j) = std::min({d.at(i - 1).at(j) + 1, d.at(i).at(j - 1) + 1, substitute});
    }
  }
}

int distance(std::string_view a, std::string_view b) noexcept {
  if (a.size() > kConsensusMaxLength || b.size() > kConsensusMaxLength) {
    return kConsensusDistanceCap;
  }
  Table d{};
  fill(a, b, d);
  return d.at(a.size()).at(b.size());
}

// Aligns `read` to `frame` and adds `weight` to what the read shows at each position of the frame:
// its character, or the gap where it has none. Characters the read has in addition are skipped.
// Where a read has characters the frame lacks: per gap between frame positions (gap g is before
// frame position g; gap frame.size() is after the last one), the weight of the reads with extra
// characters there. A read counts once per gap however many extra characters it has.
using Extras = std::array<double, kConsensusMaxLength + 1>;

void vote(std::string_view frame, std::string_view read, double weight,
          std::array<Column, kConsensusMaxLength>& columns, Extras* extras = nullptr) noexcept {
  Table d{};
  fill(frame, read, d);
  std::size_t i = frame.size();
  std::size_t j = read.size();
  std::size_t last_extra_gap = kConsensusMaxLength + 1;  // none yet
  while (i > 0U || j > 0U) {
    if (i > 0U && j > 0U &&
        d.at(i).at(j) == d.at(i - 1).at(j - 1) + (frame.at(i - 1) == read.at(j - 1) ? 0 : 1)) {
      columns.at(i - 1).at(symbol(read.at(j - 1))) += weight;
      --i;
      --j;
    } else if (i > 0U && d.at(i).at(j) == d.at(i - 1).at(j) + 1) {
      columns.at(i - 1).at(kGap) += weight;
      --i;
    } else {
      if (extras != nullptr && last_extra_gap != i) {
        extras->at(i) += weight;
        last_extra_gap = i;
      }
      --j;  // an extra character of the read
    }
  }
}

}  // namespace

void PlateConsensus::add(std::string_view text, double weight, bool valid_plate) {
  if (text.size() < kConsensusMinLength || text.size() > kConsensusMaxLength || weight <= 0.0) {
    return;
  }
  if (std::any_of(text.begin(), text.end(), [](char c) { return symbol(c) == kNoSymbol; })) {
    return;
  }
  texts_.at(next_).assign(text.begin(), text.end());
  weights_.at(next_) = weight;
  valid_.at(next_) = valid_plate;
  next_ = (next_ + 1U) % kConsensusReads;
  count_ = std::min(count_ + 1U, kConsensusReads);
}

std::size_t PlateConsensus::valid_reads() const noexcept {
  std::size_t n = 0;
  for (std::size_t i = 0; i < count_; ++i) {
    if (valid_.at(i)) {
      ++n;
    }
  }
  return n;
}

std::string PlateConsensus::aligned_to(std::size_t frame) const {
  std::array<Column, kConsensusMaxLength> columns{};
  const std::string& f = texts_.at(frame);
  for (std::size_t j = 0; j < count_; ++j) {
    vote(f, texts_.at(j), weights_.at(j), columns);
  }
  std::string agreed;
  for (std::size_t p = 0; p < f.size(); ++p) {
    // The frame's own character wins a tie (it is the starting point).
    std::size_t best = symbol(f.at(p));
    for (std::size_t s = 0; s < kSymbols; ++s) {
      if (columns.at(p).at(s) > columns.at(p).at(best)) {
        best = s;
      }
    }
    if (best != kGap) {
      agreed.push_back(character(best));
    }
  }
  return agreed;
}

double PlateConsensus::weakest_agreement(std::string_view plate) const {
  if (count_ == 0U || plate.empty() || plate.size() > kConsensusMaxLength) {
    return 0.0;
  }
  std::array<Column, kConsensusMaxLength> columns{};
  Extras extras{};
  double total = 0.0;
  for (std::size_t j = 0; j < count_; ++j) {
    vote(plate, texts_.at(j), weights_.at(j), columns, &extras);
    total += weights_.at(j);
  }
  double weakest = 1.0;
  for (std::size_t p = 0; p < plate.size(); ++p) {
    const std::size_t s = symbol(plate.at(p));
    const double share = s == kNoSymbol ? 0.0 : columns.at(p).at(s) / total;
    weakest = std::min(weakest, share);
  }
  // A character most reads have between two of the plate's characters is missing from the plate
  // (AP39X3636 among reads of AP39HX3636).
  for (std::size_t g = 0; g <= plate.size(); ++g) {
    weakest = std::min(weakest, 1.0 - extras.at(g) / total);
  }
  return weakest;
}

double PlateConsensus::cost(std::string_view plate) const {
  double total = 0.0;
  for (std::size_t i = 0; i < count_; ++i) {
    total += weights_.at(i) *
             static_cast<double>(std::min(distance(texts_.at(i), plate), kConsensusDistanceCap));
  }
  return total;
}

std::optional<PlateConsensus::Choice> PlateConsensus::choose(const PlateRules& rules,
                                                             int max_edits) const {
  std::array<std::string, kMaxCandidates> candidates{};
  std::size_t n = 0;
  const auto offer = [&](std::string_view text) {
    if (const std::optional<PlateRead> read = rules.resolve(text)) {
      const auto end = candidates.begin() + static_cast<std::ptrdiff_t>(n);
      if (n < kMaxCandidates && std::find(candidates.begin(), end, read->plate) == end) {
        candidates.at(n) = read->plate;
        ++n;
      }
    }
  };
  for (std::size_t i = 0; i < count_; ++i) {
    offer(texts_.at(i));
    offer(aligned_to(i));
  }
  if (n == 0U) {
    return std::nullopt;
  }

  Choice best;
  best.cost = std::numeric_limits<double>::max();
  best.runner_up_cost = std::numeric_limits<double>::max();
  for (std::size_t c = 0; c < n; ++c) {
    const double k = cost(candidates.at(c));
    if (k < best.cost) {
      best.runner_up_cost = std::min(best.runner_up_cost, best.cost);
      best.cost = k;
      best.plate = candidates.at(c);
    } else {
      best.runner_up_cost = std::min(best.runner_up_cost, k);
    }
  }
  best.has_runner_up = n > 1U;
  if (!best.has_runner_up) {
    best.runner_up_cost = 0.0;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    const int d = distance(texts_.at(i), best.plate);
    if (d <= max_edits) {
      ++best.supporting;
      best.supporting_weight += weights_.at(i);
    }
    if (d <= kConsensusNearEdits) {
      ++best.near;
      best.near_weight += weights_.at(i);
    }
  }
  return best;
}

bool consensus_lockable(const PlateConsensus::Choice& choice, const PlateConsensus& reads,
                        const core::AppConfig& cfg) noexcept {
  if (cfg.plate_consensus_min_reads <= 0) {
    return false;
  }
  const auto min_reads = static_cast<std::size_t>(cfg.plate_consensus_min_reads);
  const auto min_near = static_cast<std::size_t>(std::max(1, cfg.plate_min_agreeing_reads));
  if (reads.valid_reads() < min_reads || choice.supporting < min_reads) {
    return false;
  }
  if (choice.near < min_near || choice.near_weight < cfg.plate_lock_score) {
    return false;
  }
  if (choice.has_runner_up) {
    return choice.runner_up_cost - choice.cost >= cfg.plate_consensus_margin;
  }
  return choice.supporting == reads.size();
}

}  // namespace sentinel::alpr
