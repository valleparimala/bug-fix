#include "BackendRegistry.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <utility>

namespace sentinel::infer {
namespace {

std::string lower(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

bool has_suffix(const std::string& s, const std::string& suffix) {
  return !suffix.empty() && s.size() >= suffix.size() &&
         lower(s.substr(s.size() - suffix.size())) == lower(suffix);
}

std::string join(const std::vector<std::string>& items) {
  std::string out;
  for (const std::string& item : items) {
    out += (out.empty() ? "" : ", ") + item;
  }
  return out.empty() ? "none" : out;
}

}  // namespace

void BackendRegistry::add(BackendDescriptor descriptor) {
  const auto same = [&](const BackendDescriptor& b) { return b.name == descriptor.name; };
  const auto it = std::find_if(backends_.begin(), backends_.end(), same);
  if (it != backends_.end()) {
    *it = std::move(descriptor);
  } else {
    backends_.push_back(std::move(descriptor));
  }
}

bool BackendRegistry::available(std::string_view name) const {
  return std::any_of(backends_.begin(), backends_.end(),
                     [&](const BackendDescriptor& b) { return b.name == name; });
}

std::vector<std::string> BackendRegistry::names() const {
  std::vector<std::string> out;
  out.reserve(backends_.size());
  for (const BackendDescriptor& b : backends_) {
    out.push_back(b.name);
  }
  return out;
}

const BackendDescriptor& BackendRegistry::get(std::string_view name) const {
  const auto it = std::find_if(backends_.begin(), backends_.end(),
                               [&](const BackendDescriptor& b) { return b.name == name; });
  if (it == backends_.end()) {
    throw InferenceError(
        "the '" + std::string(name) +
        "' inference backend is not compiled into this build (available: " + join(names()) + ")");
  }
  return *it;
}

std::string BackendRegistry::resolve_model_file(const std::string& dir, const std::string& stem,
                                                std::string_view backend) const {
  const std::filesystem::path base = std::filesystem::path(dir) / stem;
  if (backend != "auto") {
    return base.string() + get(backend).model_extension;
  }

  if (backends_.empty()) {
    throw InferenceError("no inference backend is compiled into this build");
  }
  std::vector<const BackendDescriptor*> by_priority;
  by_priority.reserve(backends_.size());
  for (const BackendDescriptor& b : backends_) {
    by_priority.push_back(&b);
  }
  std::stable_sort(by_priority.begin(), by_priority.end(),
                   [](const BackendDescriptor* a, const BackendDescriptor* b) {
                     return a->priority > b->priority;
                   });
  for (const BackendDescriptor* b : by_priority) {
    const std::string candidate = base.string() + b->model_extension;
    if (std::filesystem::exists(candidate)) {
      return candidate;
    }
  }
  return base.string() + by_priority.back()->model_extension;
}

std::unique_ptr<IInferenceModel> BackendRegistry::load(const std::string& path,
                                                       const BackendOptions& options) const {
  if (options.backend != "auto") {
    return get(options.backend).load(path, options);
  }

  if (backends_.empty()) {
    throw InferenceError("no inference backend is compiled into this build");
  }
  const BackendDescriptor* chosen = nullptr;
  for (const BackendDescriptor& b : backends_) {
    if (has_suffix(path, b.model_extension)) {
      chosen = &b;
    }
  }
  if (chosen == nullptr) {  // unknown extension: the lowest-priority (default) backend
    chosen = &*std::min_element(backends_.begin(), backends_.end(),
                                [](const BackendDescriptor& a, const BackendDescriptor& b) {
                                  return a.priority < b.priority;
                                });
  }
  return chosen->load(path, options);
}

const BackendRegistry& default_backends() {
  static const BackendRegistry registry = [] {
    BackendRegistry r;
#ifdef SENTINEL_HAVE_OPENVINO
    r.add({"openvino", ".onnx", 0, load_openvino_model});
#endif
#ifdef SENTINEL_HAVE_RKNN
    r.add({"rknn", ".rknn", 10, load_rknn_model});
#endif
    return r;
  }();
  return registry;
}

bool backend_available(std::string_view backend) { return default_backends().available(backend); }

std::string resolve_model_file(const std::string& dir, const std::string& stem,
                               std::string_view backend) {
  return default_backends().resolve_model_file(dir, stem, backend);
}

std::unique_ptr<IInferenceModel> load_model(const std::string& path,
                                            const BackendOptions& options) {
  return default_backends().load(path, options);
}

}  // namespace sentinel::infer
