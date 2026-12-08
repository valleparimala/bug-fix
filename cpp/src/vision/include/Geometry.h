#pragma once
// Phase 1: box math. Ports `bbox_iou` and `to_percentage` from demo_paddle.py.

namespace sentinel::vision {

struct Box {
  double x1{0};
  double y1{0};
  double x2{0};
  double y2{0};
};

// Box in whole-percent units of the frame, as the dashboard expects (0-100).
struct PctBox {
  int x{0};
  int y{0};
  int w{0};
  int h{0};
};

// Intersection over union; 0 when boxes do not overlap or the union is empty.
[[nodiscard]] double iou(const Box& a, const Box& b) noexcept;

// IoU with the exact semantics of supervision's `box_iou_batch` (numpy): areas are not clamped,
// intersection is clipped at 0, and 0/0 becomes 0. Used by NMS and tracking.
[[nodiscard]] double box_iou_np(const Box& a, const Box& b) noexcept;

// Truncating conversion (same as Python `int(...)`). Throws std::invalid_argument when the
// frame size is not positive.
[[nodiscard]] PctBox to_percentage(int img_h, int img_w, double x1, double y1, double x2,
                                   double y2);

}  // namespace sentinel::vision
