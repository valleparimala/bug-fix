#pragma once
// Phase 2: plate candidate choice. Ports `_plate_candidate_info` + `choose_plate_candidate`.

#include <optional>
#include <vector>

#include "Config.h"

namespace sentinel::alpr {

// Detector output in vehicle-crop pixel coordinates.
struct PlateBox {
  int x1{0};
  int y1{0};
  int x2{0};
  int y2{0};
  double conf{0.0};
  int cls_id{0};
};

// Applies the geometry gates (min size, aspect range, max area ratio), then prefers the most
// plate-like (aspect closest to 3:1) among the near-top-confidence, non-suspicious candidates.
[[nodiscard]] std::optional<PlateBox> choose_plate_candidate(int vehicle_w, int vehicle_h,
                                                             const std::vector<PlateBox>& plates,
                                                             const core::AppConfig& cfg);

}  // namespace sentinel::alpr
