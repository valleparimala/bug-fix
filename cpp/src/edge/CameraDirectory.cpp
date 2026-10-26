#include "edge/CameraDirectory.hpp"

#include <curl/curl.h>

#include <memory>
#include <nlohmann/json.hpp>
#include <regex>
#include <utility>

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

std::string replace_first(std::string text, const std::string& from, const std::string& to) {
  const std::size_t at = text.find(from);
  if (at != std::string::npos) {
    text.replace(at, from.size(), to);
  }
  return text;
}

class StaticDirectory final : public ICameraDirectory {
 public:
  explicit StaticDirectory(std::vector<CameraConfig> cameras) : cameras_(std::move(cameras)) {}
  std::vector<CameraConfig> list() override { return cameras_; }

 private:
  std::vector<CameraConfig> cameras_;
};

class ApiDirectory final : public ICameraDirectory {
 public:
  ApiDirectory(std::string base_url, bool ai_substream)
      : url_(std::move(base_url) + "/api/cameras/"), ai_substream_(ai_substream) {}

  std::vector<CameraConfig> list() override {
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

 private:
  std::string url_;
  bool ai_substream_;
};

}  // namespace

std::string ai_stream_url(const std::string& url) {
  if (url.find("subtype=0") != std::string::npos) {
    return replace_first(url, "subtype=0", "subtype=1");
  }
  // Hikvision: channel N main stream is N01, sub stream N02 (".../Channels/101" ->
  // ".../Channels/102").
  static const std::regex hikvision(R"(/Streaming/Channels/\d+01(?![0-9]))", std::regex::icase);
  std::smatch m;
  if (!std::regex_search(url, m, hikvision)) {
    return url;
  }
  std::string out = url;
  out[static_cast<std::size_t>(m.position(0) + m.length(0)) - 1] = '2';  // ...01 -> ...02
  return out;
}

std::vector<CameraConfig> parse_cameras_json(const std::string& text, bool ai_substream) {
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(text);
  } catch (const nlohmann::json::exception& e) {
    throw DirectoryError(std::string("camera list is not valid JSON: ") + e.what());
  }
  const nlohmann::json& items = j.is_object() && j.contains("items") ? j["items"] : j;
  if (!items.is_array()) {
    throw DirectoryError("camera list has no 'items' array");
  }

  std::vector<CameraConfig> out;
  for (const auto& c : items) {
    if (!c.is_object()) {
      continue;
    }
    if (c.value("status", std::string("active")) != "active") {
      continue;
    }
    CameraConfig cam;
    cam.id = c.value("id", std::string());
    cam.name = c.value("name", std::string());
    cam.url = c.value("rtsp_url", c.value("url", std::string()));
    const std::string explicit_ai = c.value("ai_rtsp_url", std::string());
    if (!explicit_ai.empty()) {
      cam.url = explicit_ai;
    } else if (ai_substream) {
      cam.url = ai_stream_url(cam.url);
    }
    if (!cam.id.empty() && !cam.url.empty()) {
      out.push_back(std::move(cam));
    }
  }
  return out;
}

std::unique_ptr<ICameraDirectory> make_static_directory(std::vector<CameraConfig> cameras) {
  return std::make_unique<StaticDirectory>(std::move(cameras));
}

std::unique_ptr<ICameraDirectory> make_api_directory(std::string base_url, bool ai_substream) {
  return std::make_unique<ApiDirectory>(std::move(base_url), ai_substream);
}

}  // namespace sentinel::edge
