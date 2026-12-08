#pragma once
// The camera list from the Go API (`GET <base_url>/api/cameras/`), the same `cameras` table the
// dashboard edits, so adding or removing a camera starts or stops its stream without a restart.

#include <string>
#include <vector>

#include "CameraConfig.h"
#include "ICameraDirectory.h"

namespace sentinel::edge {

class ApiDirectory final : public ICameraDirectory {
 public:
  // `base_url` like http://api:8000 (no trailing path).
  ApiDirectory(std::string base_url, bool ai_substream);

  // Throws DirectoryError when the API is unreachable or answers with an error.
  std::vector<CameraConfig> list() override;

 private:
  std::string url_;
  bool ai_substream_;
};

}  // namespace sentinel::edge
