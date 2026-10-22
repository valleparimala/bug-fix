#pragma once
// Phase 6: where the edge service learns which cameras to read. The Go ingestion polls the
// `cameras` table every 5 s; the edge service polls the same data through the Go API
// (`GET /api/cameras/`), so adding / removing a camera in the dashboard starts / stops its stream
// without any restart - and without a second database client.

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace sentinel::edge {

struct CameraConfig {
  std::string id;  // camera uuid (events reference it)
  std::string name;
  std::string url;  // rtsp://... or a video file path
  friend bool operator==(const CameraConfig& a, const CameraConfig& b) {
    return a.id == b.id && a.url == b.url;
  }
};

class DirectoryError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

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

// Accepts `{"items":[...]}` (the Go API) or a bare array. Keeps entries whose status is "active"
// (a missing status counts as active) and that have an id and an `rtsp_url` / `url`.
// Throws DirectoryError on malformed JSON.
[[nodiscard]] std::vector<CameraConfig> parse_cameras_json(const std::string& json);

[[nodiscard]] std::unique_ptr<ICameraDirectory> make_static_directory(
    std::vector<CameraConfig> cameras);

// `base_url` like http://api:8000 (no trailing path).
[[nodiscard]] std::unique_ptr<ICameraDirectory> make_api_directory(std::string base_url);

}  // namespace sentinel::edge
