#pragma once
// One camera the edge service should read, and the error the camera list throws (see
// interfaces/ICameraDirectory.h).

#include <stdexcept>
#include <string>

namespace sentinel::edge {

struct CameraConfig {
  std::string id;  // camera uuid (events reference it)
  std::string name;
  std::string url;   // rtsp://... or a video file path
  bool gate{false};  // an entry or exit camera: started first when the camera limit applies
  friend bool operator==(const CameraConfig& a, const CameraConfig& b) {
    return a.id == b.id && a.url == b.url;
  }
};

class DirectoryError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

}  // namespace sentinel::edge
