#include "PlateSelector.h"

#include <algorithm>
#include <cmath>

namespace sentinel::alpr {
namespace {

constexpr int kMinPlateWidth = 10;
constexpr int kMinPlateHeight = 5;
constexpr double kConfidenceBand = 0.05;
constexpr double kIdealAspect = 3.0;
constexpr double kAspectFloor = 1e-6;

struct Candidate {
  PlateBox box;
  double aspect_distance{0.0};
  bool suspicious{false};
};

std::optional<Candidate> evaluate(int vehicle_w, int vehicle_h, const PlateBox& p,
                                  const core::AppConfig& cfg) {
  const int pw = p.x2 - p.x1;
  const int ph = p.y2 - p.y1;
  if (pw < kMinPlateWidth || ph < kMinPlateHeight) {
    return std::nullopt;
  }

  const double aspect = static_cast<double>(pw) / static_cast<double>(ph);
  if (aspect < cfg.plate_min_aspect || aspect > cfg.plate_max_aspect) {
    return std::nullopt;
  }

  const double vehicle_area = static_cast<double>(vehicle_w) * static_cast<double>(vehicle_h);
  const double area_ratio = vehicle_area != 0.0
                                ? (static_cast<double>(pw) * static_cast<double>(ph)) / vehicle_area
                                : 1.0;
  if (area_ratio > cfg.plate_max_area_ratio) {
    return std::nullopt;
  }

  Candidate c;
  c.box = p;
  c.aspect_distance = std::abs(std::log(std::max(aspect, kAspectFloor) / kIdealAspect));
  c.suspicious = area_ratio >= cfg.plate_suspicious_area_ratio;
  return c;
}

}  // namespace

std::optional<PlateBox> choose_plate_candidate(int vehicle_w, int vehicle_h,
                                               const std::vector<PlateBox>& plates,
                                               const core::AppConfig& cfg) {
  std::vector<Candidate> valid;
  for (const PlateBox& p : plates) {
    if (auto c = evaluate(vehicle_w, vehicle_h, p, cfg)) {
      valid.push_back(*c);
    }
  }
  if (valid.empty()) {
    return std::nullopt;
  }

  double top_conf = valid.front().box.conf;
  for (const Candidate& c : valid) {
    top_conf = std::max(top_conf, c.box.conf);
  }

  std::vector<Candidate> shortlist;
  for (const Candidate& c : valid) {
    if (c.box.conf >= top_conf - kConfidenceBand) {
      shortlist.push_back(c);
    }
  }
  std::vector<Candidate> normal;
  for (const Candidate& c : shortlist) {
    if (!c.suspicious) {
      normal.push_back(c);
    }
  }
  if (!normal.empty()) {
    shortlist = std::move(normal);
  }

  // Lowest (aspect_distance, -conf); the first of equal candidates wins.
  const Candidate* best = &shortlist.front();
  for (const Candidate& c : shortlist) {
    const bool better = c.aspect_distance < best->aspect_distance ||
                        (c.aspect_distance == best->aspect_distance && c.box.conf > best->box.conf);
    if (better) {
      best = &c;
    }
  }
  return best->box;
}

}  // namespace sentinel::alpr
