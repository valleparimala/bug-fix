#include "Geometry.h"

#include <algorithm>
#include <stdexcept>

namespace sentinel::vision {

double iou(const Box& a, const Box& b) noexcept {
  const double ix1 = std::max(a.x1, b.x1);
  const double iy1 = std::max(a.y1, b.y1);
  const double ix2 = std::min(a.x2, b.x2);
  const double iy2 = std::min(a.y2, b.y2);
  const double iw = std::max(0.0, ix2 - ix1);
  const double ih = std::max(0.0, iy2 - iy1);
  const double inter = iw * ih;
  if (inter <= 0.0) {
    return 0.0;
  }
  const double area_a = std::max(0.0, a.x2 - a.x1) * std::max(0.0, a.y2 - a.y1);
  const double area_b = std::max(0.0, b.x2 - b.x1) * std::max(0.0, b.y2 - b.y1);
  const double uni = area_a + area_b - inter;
  return uni > 0.0 ? inter / uni : 0.0;
}

double box_iou_np(const Box& a, const Box& b) noexcept {
  const double tl_x = std::max(a.x1, b.x1);
  const double tl_y = std::max(a.y1, b.y1);
  const double br_x = std::min(a.x2, b.x2);
  const double br_y = std::min(a.y2, b.y2);
  const double inter = std::max(br_x - tl_x, 0.0) * std::max(br_y - tl_y, 0.0);
  const double den = (a.x2 - a.x1) * (a.y2 - a.y1) + (b.x2 - b.x1) * (b.y2 - b.y1) - inter;
  return den == 0.0 ? 0.0 : inter / den;
}

PctBox to_percentage(int img_h, int img_w, double x1, double y1, double x2, double y2) {
  if (img_h <= 0 || img_w <= 0) {
    throw std::invalid_argument("frame size must be positive");
  }
  const auto w = static_cast<double>(img_w);
  const auto h = static_cast<double>(img_h);
  PctBox out;
  out.x = static_cast<int>((x1 / w) * 100);
  out.y = static_cast<int>((y1 / h) * 100);
  out.w = static_cast<int>(((x2 - x1) / w) * 100);
  out.h = static_cast<int>(((y2 - y1) / h) * 100);
  return out;
}

}  // namespace sentinel::vision
