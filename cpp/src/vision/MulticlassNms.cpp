#include "vision/MulticlassNms.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace sentinel::vision {
namespace {

Box box_at(const std::vector<float>& boxes, std::size_t i) {
  const float* b = boxes.data() + i * 4;
  // ONNX NonMaxSuppression accepts either corner order; normalise like the reference.
  return {static_cast<double>(std::min(b[0], b[2])), static_cast<double>(std::min(b[1], b[3])),
          static_cast<double>(std::max(b[0], b[2])), static_cast<double>(std::max(b[1], b[3]))};
}

}  // namespace

std::vector<ClassBox> multiclass_nms(const std::vector<float>& boxes,
                                     const std::vector<float>& scores, std::size_t n,
                                     std::size_t classes, const MulticlassNmsParams& params) {
  if (boxes.size() != n * 4 || scores.size() != classes * n) {
    throw std::invalid_argument("multiclass_nms: buffer sizes do not match n and classes");
  }

  std::vector<ClassBox> selected;
  std::vector<std::size_t> order;
  for (std::size_t c = 0; c < classes; ++c) {
    const float* s = scores.data() + c * n;

    order.clear();
    for (std::size_t i = 0; i < n; ++i) {
      if (static_cast<double>(s[i]) > params.score_threshold) {
        order.push_back(i);
      }
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return s[a] > s[b]; });

    std::vector<Box> kept;
    for (const std::size_t i : order) {
      if (kept.size() >= params.max_per_class) {
        break;
      }
      const Box candidate = box_at(boxes, i);
      const bool suppressed = std::any_of(kept.begin(), kept.end(), [&](const Box& k) {
        return box_iou_np(candidate, k) > params.iou_threshold;
      });
      if (suppressed) {
        continue;
      }
      kept.push_back(candidate);
      selected.push_back({static_cast<int>(c), static_cast<double>(s[i]), candidate});
    }
  }

  std::stable_sort(selected.begin(), selected.end(),
                   [](const ClassBox& a, const ClassBox& b) { return a.score > b.score; });
  if (selected.size() > params.keep_top_k) {
    selected.resize(params.keep_top_k);
  }

  // Paddle's native op (what the Python worker consumes) lists the survivors grouped by class,
  // best score first within a class. The stable sort keeps the score order inside each class.
  std::stable_sort(selected.begin(), selected.end(),
                   [](const ClassBox& a, const ClassBox& b) { return a.cls < b.cls; });
  return selected;
}

}  // namespace sentinel::vision
