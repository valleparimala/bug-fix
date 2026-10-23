#include <algorithm>
#include <filesystem>
#include <stdexcept>

#include "infer/InferenceModel.hpp"

namespace sentinel::infer {
namespace {

std::string lower(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

bool has_suffix(const std::string& s, std::string_view suffix) {
  return s.size() >= suffix.size() && lower(s.substr(s.size() - suffix.size())) == suffix;
}

}  // namespace

bool backend_available(std::string_view backend) {
  if (backend == "openvino") {
#ifdef SENTINEL_HAVE_OPENVINO
    return true;
#else
    return false;
#endif
  }
  if (backend == "rknn") {
#ifdef SENTINEL_HAVE_RKNN
    return true;
#else
    return false;
#endif
  }
  return false;
}

std::string resolve_model_file(const std::string& dir, const std::string& stem,
                               std::string_view backend) {
  const std::filesystem::path base = std::filesystem::path(dir) / stem;
  if (backend == "openvino") return base.string() + ".onnx";
  if (backend == "rknn") return base.string() + ".rknn";
  if (backend == "auto") {
    std::string rknn = base.string() + ".rknn";
    if (backend_available("rknn") && std::filesystem::exists(rknn)) return rknn;
    return base.string() + ".onnx";
  }
  throw std::invalid_argument("unknown inference backend '" + std::string(backend) +
                              "' (expected auto, openvino or rknn)");
}

std::unique_ptr<IInferenceModel> load_model(const std::string& path,
                                            const BackendOptions& options) {
  std::string backend = options.backend;
  if (backend == "auto") backend = has_suffix(path, ".rknn") ? "rknn" : "openvino";

  if (backend == "openvino") {
#ifdef SENTINEL_HAVE_OPENVINO
    return load_openvino_model(path, options);
#else
    throw InferenceError("the OpenVINO backend is not compiled into this build (model " + path +
                         ")");
#endif
  }
  if (backend == "rknn") {
#ifdef SENTINEL_HAVE_RKNN
    return load_rknn_model(path, options);
#else
    throw InferenceError("the RKNN backend is not compiled into this build (model " + path +
                         "); build with -DSENTINEL_WITH_RKNN=ON on the target");
#endif
  }
  throw InferenceError("unknown inference backend '" + backend +
                       "' (expected auto, openvino or rknn)");
}

}  // namespace sentinel::infer
