#pragma once
// Which cameras the edge service runs when the camera list holds more than it may run
// (MAX_ACTIVE_CAMERAS). The API already refuses switching on more than the limit; this is the
// safety net for lists the API did not check: a database from before the limit (NVR discovery used
// to switch on every channel), a SENTINEL_CAMERAS list, or a hand-edited row. Without it, 60 NVR
// channels would each get a decoder and the board would run out of CPU and memory.
//
// Order of preference, so the running set does not change from one poll to the next and the gate
// is never the camera left out:
//   1. cameras already running (`running` ids),
//   2. entry / exit cameras (CameraConfig::gate),
//   3. by name, then id (stable across polls).

#include <cstddef>
#include <string>
#include <vector>

#include "CameraConfig.h"

namespace sentinel::edge {

struct CameraSelection {
  std::vector<CameraConfig> run;       // at most `max_cameras`, in the order of preference
  std::vector<CameraConfig> left_out;  // wanted, but over the limit
};

// `max_cameras` 0 = no limit: everything wanted runs.
[[nodiscard]] CameraSelection select_cameras(const std::vector<CameraConfig>& wanted,
                                             const std::vector<std::string>& running,
                                             std::size_t max_cameras);

}  // namespace sentinel::edge
