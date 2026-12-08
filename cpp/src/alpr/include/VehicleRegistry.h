#pragma once
// Phase 2: stable vehicle identity. Ports `get_stable_vehicle_id`, `compatible_class`, the
// `active_vehicles` bookkeeping and the garbage collection from demo_paddle.py's callback.

#include <cstddef>
#include <functional>
#include <list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Config.h"
#include "VehicleState.h"

namespace sentinel::alpr {

// Coarse size group used only to veto implausible ID stitches (car vs bus, ...).
[[nodiscard]] bool compatible_class(std::string_view a, std::string_view b);

struct Observation {
  std::string camera_id;
  int track_id{0};
  IntBox bbox;
  std::string category;  // raw per-frame class name; empty or "unknown" = no information
  double now{0.0};       // seconds
  int frame_w{0};
  int frame_h{0};
  // Tracker ids visible in this frame (STITCH_EXCLUDE_LIVE keeps their states from being stolen).
  const std::vector<int>* live_track_ids{nullptr};
};

struct ObserveResult {
  VehicleState& state;
  bool is_new;
  bool stitched;  // tracker ID changed but matched an existing vehicle
};

// Owns every active VehicleState. States live in a std::list so references handed out by
// observe() stay valid until that vehicle is expired.
class VehicleRegistry {
 public:
  // Produces the 8-character suffix for a brand-new vehicle id (injected for testability).
  using IdSuffixGenerator = std::function<std::string()>;

  VehicleRegistry(const core::AppConfig& cfg, IdSuffixGenerator next_suffix);

  // Resolves the stable id (exact tracker match -> stitch -> new), creates or updates the
  // state, and updates the class vote.
  ObserveResult observe(const Observation& obs);

  // Detaches `state`'s current track from a stitched vehicle whose plate it contradicts: the track
  // continues as a new vehicle carrying its own reads; `state` keeps its plate and expires
  // normally. Returns the new vehicle.
  VehicleState& split_stitched(VehicleState& state, double now);

  // Treats `seconds` of silence from `camera_id` as not having happened for the vehicles seen on
  // it, so they are not expired or stitched away because the camera paused.
  void credit_idle(std::string_view camera_id, double seconds);

  // Drops vehicles unseen for longer than `track_grace_sec`; returns how many were removed.
  // `on_expired`, when given, sees each vehicle just before it is dropped (the departure log).
  using ExpiredCallback = std::function<void(const VehicleState&)>;
  std::size_t expire(double now, const ExpiredCallback& on_expired = {});

  [[nodiscard]] VehicleState* find(std::string_view stable_id);
  // Active vehicles in creation order (read-only; for diagnostics and tests).
  [[nodiscard]] const std::list<VehicleState>& states() const noexcept { return states_; }
  [[nodiscard]] std::size_t size() const noexcept { return states_.size(); }
  [[nodiscard]] bool has_camera(std::string_view camera_id) const;

 private:
  VehicleState* resolve(const Observation& obs, bool& stitched);
  [[nodiscard]] std::optional<double> stitch_score(const Observation& obs,
                                                   const VehicleState& s) const;

  const core::AppConfig& cfg_;
  IdSuffixGenerator next_suffix_;
  std::list<VehicleState> states_;
};

}  // namespace sentinel::alpr
