#include "directory/StaticDirectory.h"

#include <utility>

namespace sentinel::edge {

StaticDirectory::StaticDirectory(std::vector<CameraConfig> cameras)
    : cameras_(std::move(cameras)) {}

std::vector<CameraConfig> StaticDirectory::list() { return cameras_; }

}  // namespace sentinel::edge
