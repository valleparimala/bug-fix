#include "alpr/VehicleRegistry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

#include "vision/Geometry.hpp"

namespace sentinel::alpr {
namespace {

enum class SizeGroup : std::uint8_t { kUnknown, kSmall, kTwoWheeler, kLarge };

SizeGroup size_group(std::string_view cls) {
  static const std::map<std::string, SizeGroup, std::less<>> groups = {
      {"car", SizeGroup::kSmall},
      {"suv", SizeGroup::kSmall},
      {"sports_car", SizeGroup::kSmall},
      {"van", SizeGroup::kSmall},
      {"motorcycle", SizeGroup::kTwoWheeler},
      {"scooter", SizeGroup::kTwoWheeler},
      {"tricycle", SizeGroup::kTwoWheeler},
      {"rickshaw", SizeGroup::kTwoWheeler},
      {"bus", SizeGroup::kLarge},
      {"truck", SizeGroup::kLarge},
      {"heavy_truck", SizeGroup::kLarge},
      {"fire_truck", SizeGroup::kLarge},
      {"pickup_truck", SizeGroup::kLarge},
      {"machinery_vehicle", SizeGroup::kLarge},
      {"ambulance", SizeGroup::kLarge},
  };
  const auto it = groups.find(cls);
  return it == groups.end() ? SizeGroup::kUnknown : it->second;
}

bool is_unknown(std::string_view c) { return c.empty() || c == "unknown"; }

vision::Box to_box(const IntBox& b) {
  return {static_cast<double>(b.x1), static_cast<double>(b.y1), static_cast<double>(b.x2),
          static_cast<double>(b.y2)};
}

// Highest count wins; ties go to the entry that appears first in the buffer.
std::string vote(const std::vector<std::string>& buffer) {
  std::string best;
  int best_count = 0;
  for (const std::string& candidate : buffer) {
    const int n = static_cast<int>(std::count(buffer.begin(), buffer.end(), candidate));
    if (n > best_count) {
      best_count = n;
      best = candidate;
    }
  }
  return best;
}

}  // namespace

bool compatible_class(std::string_view a, std::string_view b) {
  if (is_unknown(a) || is_unknown(b)) return true;  // not enough information to veto
  return size_group(a) == size_group(b);
}

VehicleRegistry::VehicleRegistry(const core::AppConfig& cfg, IdSuffixGenerator next_suffix)
    : cfg_(cfg), next_suffix_(std::move(next_suffix)) {}

VehicleState* VehicleRegistry::resolve(const Observation& obs, bool& stitched) {
  stitched = false;

  // 1. Exact tracker id on the same camera: cheapest and most reliable.
  for (VehicleState& s : states_) {
    if (s.camera_id == obs.camera_id && s.track_id == obs.track_id) return &s;
  }

  // 2. Tracker id changed: stitch to a recent, overlapping, nearby vehicle of a compatible class.
  const double b_cx = (static_cast<double>(obs.bbox.x1) + static_cast<double>(obs.bbox.x2)) / 2.0;
  const double b_cy = (static_cast<double>(obs.bbox.y1) + static_cast<double>(obs.bbox.y2)) / 2.0;
  const auto fw = static_cast<double>(obs.frame_w);
  const auto fh = static_cast<double>(obs.frame_h);
  const double frame_diag = std::pow(fw * fw + fh * fh, 0.5);

  VehicleState* best = nullptr;
  double best_score = -1.0;
  for (VehicleState& s : states_) {
    if (s.camera_id != obs.camera_id) continue;
    if (obs.now - s.last_seen > cfg_.track_grace_sec) continue;
    if (!compatible_class(obs.category, s.final_category)) continue;

    const double overlap = vision::iou(to_box(obs.bbox), to_box(s.bbox));
    if (overlap < cfg_.stitch_min_iou) continue;

    const double s_cx = (static_cast<double>(s.bbox.x1) + static_cast<double>(s.bbox.x2)) / 2.0;
    const double s_cy = (static_cast<double>(s.bbox.y1) + static_cast<double>(s.bbox.y2)) / 2.0;
    const double dist =
        std::pow((b_cx - s_cx) * (b_cx - s_cx) + (b_cy - s_cy) * (b_cy - s_cy), 0.5);
    const double norm_dist = frame_diag > 0.0 ? dist / frame_diag : 1.0;
    if (norm_dist > cfg_.stitch_max_center_dist) continue;

    const double score = overlap - norm_dist;  // reward overlap, penalise centre distance
    if (score > best_score) {
      best_score = score;
      best = &s;
    }
  }
  if (best != nullptr) {
    stitched = true;
    return best;
  }
  return nullptr;
}

ObserveResult VehicleRegistry::observe(const Observation& obs) {
  bool stitched = false;
  VehicleState* state = resolve(obs, stitched);
  bool is_new = false;

  if (state == nullptr) {
    // 3. Genuinely new vehicle.
    VehicleState& created = states_.emplace_back();
    created.stable_id = obs.camera_id + "_" + next_suffix_();
    created.camera_id = obs.camera_id;
    created.first_seen = obs.now;
    state = &created;
    is_new = true;
  }
  state->last_seen = obs.now;
  state->track_id = obs.track_id;
  state->bbox = obs.bbox;

  state->category_buffer.push_back(obs.category);
  const auto cap = static_cast<std::size_t>(cfg_.category_buffer_size);
  if (state->category_buffer.size() > cap) {
    state->category_buffer.erase(state->category_buffer.begin());
  }
  state->final_category = vote(state->category_buffer);

  return ObserveResult{*state, is_new, stitched};
}

std::size_t VehicleRegistry::expire(double now) {
  const std::size_t before = states_.size();
  states_.remove_if(
      [&](const VehicleState& s) { return now - s.last_seen > cfg_.track_grace_sec; });
  return before - states_.size();
}

VehicleState* VehicleRegistry::find(std::string_view stable_id) {
  for (VehicleState& s : states_) {
    if (s.stable_id == stable_id) return &s;
  }
  return nullptr;
}

bool VehicleRegistry::has_camera(std::string_view camera_id) const {
  return std::any_of(states_.begin(), states_.end(),
                     [&](const VehicleState& s) { return s.camera_id == camera_id; });
}

}  // namespace sentinel::alpr
