#pragma once
// Where the edge service learns which cameras to read: the Go API
// (edge/directory/ApiDirectory) or a fixed list (edge/directory/StaticDirectory).

#include <vector>

#include "CameraConfig.h"

namespace sentinel::edge {

class ICameraDirectory {
 public:
  ICameraDirectory() = default;
  virtual ~ICameraDirectory() = default;
  ICameraDirectory(const ICameraDirectory&) = delete;
  ICameraDirectory& operator=(const ICameraDirectory&) = delete;
  ICameraDirectory(ICameraDirectory&&) = delete;
  ICameraDirectory& operator=(ICameraDirectory&&) = delete;

  // Active cameras right now. Throws DirectoryError when the source is unreachable (the caller
  // keeps its current cameras running and tries again later).
  virtual std::vector<CameraConfig> list() = 0;
};

}  // namespace sentinel::edge
