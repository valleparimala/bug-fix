#pragma once
// Phase 4: multi-class NMS that used to live inside the exported PP-YOLOE graph
// (Paddle `multiclass_nms3` -> ONNX NonMaxSuppression + TopK). Moving it out of the model is
// required by NPU backends (RKNN cannot run NMS) and avoids OpenVINO's dynamic-rank Squeeze.
// Parameters are the ones baked into the exported graph (iou 0.7, score 0.01, 1000/class, top 300).

#include <cstddef>
#include <vector>

#include "Geometry.h"

namespace sentinel::vision {

struct MulticlassNmsParams {
  double iou_threshold{0.7};
  double score_threshold{0.01};
  std::size_t max_per_class{1000};
  std::size_t keep_top_k{300};
};

struct ClassBox {
  int cls{0};
  double score{0.0};
  Box box;
};

// boxes: n x 4 row-major (x1, y1, x2, y2); scores: classes x n row-major (class-major).
// Per class: candidates with score > threshold, visited by descending score, kept when their IoU
// with every kept box is <= iou_threshold, at most max_per_class kept. All classes are then
// merged and the keep_top_k best by score survive; they are returned grouped by class
// (ascending), best score first within a class, which is the order of Paddle's native op.
// Throws std::invalid_argument when the buffers do not match n and classes.
[[nodiscard]] std::vector<ClassBox> multiclass_nms(const std::vector<float>& boxes,
                                                   const std::vector<float>& scores, std::size_t n,
                                                   std::size_t classes,
                                                   const MulticlassNmsParams& params = {});

}  // namespace sentinel::vision
