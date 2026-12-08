#include "directory/ApiDirectory.h"

#include <curl/curl.h>

#include <memory>
#include <utility>

#include "CameraDirectory.h"

namespace sentinel::edge {
namespace {

std::size_t append_to_string(char* data, std::size_t size, std::size_t count, void* user) {
  auto* out = static_cast<std::string*>(user);
  out->append(data, size * count);
  return size * count;
}

struct CurlDeleter {
  void operator()(CURL* c) const noexcept { curl_easy_cleanup(c); }
};

}  // namespace

ApiDirectory::ApiDirectory(std::string base_url, bool ai_substream)
    : url_(std::move(base_url) + "/api/cameras/"), ai_substream_(ai_substream) {}

std::vector<CameraConfig> ApiDirectory::list() {
  const std::unique_ptr<CURL, CurlDeleter> curl(curl_easy_init());
  if (!curl) {
    throw DirectoryError("cannot initialise libcurl");
  }
  std::string body;
  curl_easy_setopt(curl.get(), CURLOPT_URL, url_.c_str());
  curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, &append_to_string);
  curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);
  curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 5L);
  curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 3L);
  curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);  // HTTP >= 400 -> error
  curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);     // required for multi-threaded programs
  const CURLcode rc = curl_easy_perform(curl.get());
  if (rc != CURLE_OK) {
    throw DirectoryError("GET " + url_ + " failed: " + curl_easy_strerror(rc));
  }
  return parse_cameras_json(body, ai_substream_);
}

}  // namespace sentinel::edge
