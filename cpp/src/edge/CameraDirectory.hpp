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
// With `ai_substream`, each camera url is rewritten to its low-resolution stream (see
// ai_stream_url) unless the entry carries an explicit `ai_rtsp_url`.
// Throws DirectoryError on malformed JSON.
[[nodiscard]] std::vector<CameraConfig> parse_cameras_json(const std::string& json,
                                                           bool ai_substream = false);

[[nodiscard]] std::unique_ptr<ICameraDirectory> make_static_directory(
    std::vector<CameraConfig> cameras);

// Low-resolution stream URL for the AI: Dahua/Amcrest `subtype=0` -> `subtype=1`, Hikvision
// `/Streaming/Channels/N01` -> `N02`. Anything else is returned unchanged (video files, unknown
// vendors): set `ai_rtsp_url` in the camera entry for those.
[[nodiscard]] std::string ai_stream_url(const std::string& url);

// `base_url` like http://api:8000 (no trailing path).
[[nodiscard]] std::unique_ptr<ICameraDirectory> make_api_directory(std::string base_url,
                                                                   bool ai_substream = false);

}  // namespace sentinel::edge
