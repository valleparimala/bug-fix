#pragma once
// A fixed camera list (SENTINEL_CAMERAS), for tests and setups without the Go API.

#include <vector>

#include "CameraConfig.h"
#include "ICameraDirectory.h"

namespace sentinel::edge {

class StaticDirectory final : public ICameraDirectory {
 public:
  explicit StaticDirectory(std::vector<CameraConfig> cameras);
  std::vector<CameraConfig> list() override;

 private:
  std::vector<CameraConfig> cameras_;
};

}  // namespace sentinel::edge
