#pragma once
// Phase 3: non-maximum suppression + size gate. Ports `sv.Detections.with_nms(threshold,
// class_agnostic=True)` and the box-size gate from the worker callback.

#include <cstddef>
#include <vector>

#include "Detection.h"

namespace sentinel::vision {

// Class-agnostic greedy NMS: visit boxes by descending confidence, drop later boxes whose IoU
// with a kept box exceeds `iou_threshold`. Returns the kept indices in ORIGINAL order.
// Equal confidences are visited in reverse input order (what numpy's stable small-array sort +
// flip produces). Throws std::invalid_argument when the threshold is outside [0, 1].
[[nodiscard]] std::vector<std::size_t> nms_class_agnostic(const std::vector<Detection>& dets,
                                                          double iou_threshold);

// Keeps indices (ascending) whose box is at least `min_w` x `min_h` pixels.
[[nodiscard]] std::vector<std::size_t> filter_min_size(const std::vector<Detection>& dets,
                                                       const std::vector<std::size_t>& indices,
                                                       double min_w, double min_h);

}  // namespace sentinel::vision
