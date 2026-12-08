#include "VehicleRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

#include "Geometry.h"
#include "Log.h"

namespace sentinel::alpr {

constexpr core::Logger kLog{"VehicleRegistry"};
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
  if (is_unknown(a) || is_unknown(b)) {
    return true;  // not enough information to veto
  }
  return size_group(a) == size_group(b);
}

namespace {

void record_travel(VehicleState& s, const Observation& obs) {
  const double cx = (static_cast<double>(obs.bbox.x1) + static_cast<double>(obs.bbox.x2)) / 2.0;
  const double cy = (static_cast<double>(obs.bbox.y1) + static_cast<double>(obs.bbox.y2)) / 2.0;
  if (!s.has_origin) {
    s.origin_x = cx;
    s.origin_y = cy;
    s.has_origin = true;
    return;
  }
  const auto fw = static_cast<double>(obs.frame_w);
  const auto fh = static_cast<double>(obs.frame_h);
  const double diag = std::sqrt(fw * fw + fh * fh);
  if (diag <= 0.0) {
    return;
  }
  const double moved =
      std::sqrt((cx - s.origin_x) * (cx - s.origin_x) + (cy - s.origin_y) * (cy - s.origin_y)) /
      diag;
  s.travel = std::max(s.travel, moved);
}

}  // namespace

VehicleRegistry::VehicleRegistry(const core::AppConfig& cfg, IdSuffixGenerator next_suffix)
    : cfg_(cfg), next_suffix_(std::move(next_suffix)) {}

// How well `s` fits the new observation as a continuation of the same vehicle, or nullopt when it
// fails a gate (other camera, expired, incompatible class, still visible, too little overlap, too
// far).
std::optional<double> VehicleRegistry::stitch_score(const Observation& obs,
                                                    const VehicleState& s) const {
  if (s.camera_id != obs.camera_id || obs.now - s.last_seen > cfg_.track_grace_sec ||
      !compatible_class(obs.category, s.final_category)) {
    return std::nullopt;
  }
  // Never steal a state whose own track is still visible this frame.
  if (cfg_.stitch_exclude_live &&
      (s.last_seen >= obs.now || (obs.live_track_ids != nullptr &&
                                  std::find(obs.live_track_ids->begin(), obs.live_track_ids->end(),
                                            s.track_id) != obs.live_track_ids->end()))) {
    return std::nullopt;
  }

  const double overlap = vision::iou(to_box(obs.bbox), to_box(s.bbox));
  if (overlap < cfg_.stitch_min_iou) {
    return std::nullopt;
  }

  const double b_cx = (static_cast<double>(obs.bbox.x1) + static_cast<double>(obs.bbox.x2)) / 2.0;
  const double b_cy = (static_cast<double>(obs.bbox.y1) + static_cast<double>(obs.bbox.y2)) / 2.0;
  const double s_cx = (static_cast<double>(s.bbox.x1) + static_cast<double>(s.bbox.x2)) / 2.0;
  const double s_cy = (static_cast<double>(s.bbox.y1) + static_cast<double>(s.bbox.y2)) / 2.0;
  const auto fw = static_cast<double>(obs.frame_w);
  const auto fh = static_cast<double>(obs.frame_h);
  const double frame_diag = std::pow(fw * fw + fh * fh, 0.5);
  const double dist = std::pow((b_cx - s_cx) * (b_cx - s_cx) + (b_cy - s_cy) * (b_cy - s_cy), 0.5);
  const double norm_dist = frame_diag > 0.0 ? dist / frame_diag : 1.0;
  if (norm_dist > cfg_.stitch_max_center_dist) {
    return std::nullopt;
  }
  return overlap - norm_dist;  // reward overlap, penalise centre distance
}

VehicleState* VehicleRegistry::resolve(const Observation& obs, bool& stitched) {
  stitched = false;

  // 1. Exact tracker id on the same camera: cheapest and most reliable.
  for (VehicleState& s : states_) {
    if (s.camera_id == obs.camera_id && s.track_id == obs.track_id) {
      return &s;
    }
  }

  // 2. Tracker id changed: stitch to the best-fitting recent vehicle.
  VehicleState* best = nullptr;
  double best_score = -1.0;
  for (VehicleState& s : states_) {
    const std::optional<double> score = stitch_score(obs, s);
    if (score && *score > best_score) {
      best_score = *score;
      best = &s;
    }
  }
  if (best == nullptr || best_score < cfg_.stitch_min_score) {
    return nullptr;
  }
  stitched = true;
  // A new track brings no reads, so a locked plate must be re-confirmed by this track's own reads.
  if (cfg_.stitch_split_on_plate_conflict && best->plates.locked()) {
    best->plates.begin_reverify(obs.now);
    best->ocr_reads = 0;
  }
  return best;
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
  record_travel(*state, obs);

  state->category_buffer.push_back(obs.category);
  const auto cap = static_cast<std::size_t>(cfg_.category_buffer_size);
  if (state->category_buffer.size() > cap) {
    state->category_buffer.erase(state->category_buffer.begin());
  }
  state->final_category = vote(state->category_buffer);

  return ObserveResult{*state, is_new, stitched};
}

VehicleState& VehicleRegistry::split_stitched(VehicleState& state, double now) {
  VehicleState& created = states_.emplace_back();
  created.stable_id = state.camera_id + "_" + next_suffix_();
  created.camera_id = state.camera_id;
  created.track_id = state.track_id;
  created.first_seen = state.plates.stitched_at() > 0.0 ? state.plates.stitched_at() : now;
  created.last_seen = now;
  created.bbox = state.bbox;
  created.category_buffer = state.category_buffer;
  created.final_category = state.final_category;
  created.frames_seen = state.frames_seen;
  created.last_ocr_frame = state.last_ocr_frame;
  created.ocr_reads = state.ocr_reads;
  const std::string old_plate = state.plates.locked().value_or("");
  created.plates = state.plates.detach_stitched();
  // The old state keeps its plate and expires normally; it no longer owns this track.
  state.track_id = -1;
  static_cast<void>(created.plates.submit(std::nullopt, 0.0, cfg_));
  kLog.info("track split from a stitched vehicle: its plate reads disagree with the old plate",
            {{"camera", state.camera_id},
             {"track", std::to_string(created.track_id)},
             {"old_vehicle", state.stable_id},
             {"old_plate", old_plate},
             {"new_vehicle", created.stable_id}});
  return created;
}

void VehicleRegistry::credit_idle(std::string_view camera_id, double seconds) {
  for (VehicleState& s : states_) {
    if (s.camera_id == camera_id) {
      s.last_seen += seconds;
    }
  }
}

std::size_t VehicleRegistry::expire(double now, const ExpiredCallback& on_expired) {
  const std::size_t before = states_.size();
  states_.remove_if([&](const VehicleState& s) {
    const bool gone = now - s.last_seen > cfg_.track_grace_sec;
    if (gone && on_expired) {
      on_expired(s);
    }
    return gone;
  });
  return before - states_.size();
}

VehicleState* VehicleRegistry::find(std::string_view stable_id) {
  for (VehicleState& s : states_) {
    if (s.stable_id == stable_id) {
      return &s;
    }
  }
  return nullptr;
}

bool VehicleRegistry::has_camera(std::string_view camera_id) const {
  return std::any_of(states_.begin(), states_.end(),
                     [&](const VehicleState& s) { return s.camera_id == camera_id; });
}

}  // namespace sentinel::alpr
