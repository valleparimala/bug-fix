#include "CameraSelection.h"

#include <algorithm>
#include <cstddef>

namespace sentinel::edge {

CameraSelection select_cameras(const std::vector<CameraConfig>& wanted,
                               const std::vector<std::string>& running, std::size_t max_cameras) {
  CameraSelection out;
  if ((max_cameras == 0U) || (wanted.size() <= max_cameras)) {
    out.run = wanted;
    return out;
  }
  const auto is_running = [&running](const CameraConfig& c) {
    return std::find(running.begin(), running.end(), c.id) != running.end();
  };
  // Strict order of preference (ids are unique, so no two cameras compare equal).
  const auto preferred = [&is_running](const CameraConfig& a, const CameraConfig& b) {
    const bool a_running = is_running(a);
    const bool b_running = is_running(b);
    if (a_running != b_running) {
      return a_running;
    }
    if (a.gate != b.gate) {
      return a.gate;
    }
    if (a.name != b.name) {
      return a.name < b.name;
    }
    return a.id < b.id;
  };
  std::vector<CameraConfig> ordered = wanted;
  std::sort(ordered.begin(), ordered.end(), preferred);
  const auto split = ordered.begin() + static_cast<std::ptrdiff_t>(max_cameras);
  out.run.assign(ordered.begin(), split);
  out.left_out.assign(split, ordered.end());
  return out;
}

}  // namespace sentinel::edge
