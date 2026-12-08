#include "CameraDirectory.h"

#include <memory>
#include <nlohmann/json.hpp>
#include <regex>
#include <utility>

#include "directory/ApiDirectory.h"
#include "directory/StaticDirectory.h"

namespace sentinel::edge {
namespace {

std::string replace_first(std::string text, const std::string& from, const std::string& to) {
  const std::size_t at = text.find(from);
  if (at != std::string::npos) {
    text.replace(at, from.size(), to);
  }
  return text;
}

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
  // "items": null is how an older API reported an empty list: no cameras, not an error.
  if (j.is_object() && j.contains("items") && j["items"].is_null()) {
    return {};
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
    const auto role = c.find("gate_role");
    if ((role != c.end()) && role->is_string()) {
      const auto& r = role->get_ref<const std::string&>();
      cam.gate = (r == "entry") || (r == "exit");
    }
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
