#include "Nms.h"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace sentinel::vision {

std::vector<std::size_t> nms_class_agnostic(const std::vector<Detection>& dets,
                                            double iou_threshold) {
  if (iou_threshold < 0.0 || iou_threshold > 1.0) {
    throw std::invalid_argument("NMS iou_threshold must be within [0, 1]");
  }
  const std::size_t n = dets.size();

  // numpy: flip(argsort(score)) -> ascending stable order, reversed.
  std::vector<std::size_t> order(n);
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin(), order.end(),
                   [&](std::size_t a, std::size_t b) { return dets[a].conf < dets[b].conf; });
  std::reverse(order.begin(), order.end());

  std::vector<bool> keep(n, true);  // indexed by position in `order`
  for (std::size_t i = 0; i < n; ++i) {
    if (!keep[i]) {
      continue;
    }
    for (std::size_t j = 0; j < n; ++j) {
      if (j == i) {
        continue;  // reference subtracts the identity matrix
      }
      if (box_iou_np(dets[order[i]].box, dets[order[j]].box) > iou_threshold) {
        keep[j] = false;
      }
    }
  }

  std::vector<bool> keep_original(n, false);
  for (std::size_t pos = 0; pos < n; ++pos) {
    keep_original[order[pos]] = keep[pos];
  }

  std::vector<std::size_t> kept;
  for (std::size_t i = 0; i < n; ++i) {
    if (keep_original[i]) {
      kept.push_back(i);
    }
  }
  return kept;
}

std::vector<std::size_t> filter_min_size(const std::vector<Detection>& dets,
                                         const std::vector<std::size_t>& indices, double min_w,
                                         double min_h) {
  std::vector<std::size_t> out;
  for (const std::size_t i : indices) {
    const Box& b = dets[i].box;
    if ((b.x2 - b.x1) >= min_w && (b.y2 - b.y1) >= min_h) {
      out.push_back(i);
    }
  }
  return out;
}

}  // namespace sentinel::vision
