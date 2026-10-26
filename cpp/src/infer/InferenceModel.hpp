#pragma once
// Inference backend interface. Engines and the pipeline only see this; OpenVINO (Intel CPU/iGPU,
// ONNX files) and RKNN (Rockchip NPU, .rknn files) are interchangeable implementations chosen at
// start-up, so moving to the RK3588 board changes a setting and a model file, not code.
//
// New backends plug in through the BackendRegistry (below) without touching the pipeline, the
// engines or the loader: describe the backend, register it, done.

#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "infer/Tensor.hpp"

namespace sentinel::infer {

class InferenceError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class IInferenceModel {
 public:
  IInferenceModel() = default;
  virtual ~IInferenceModel() = default;
  IInferenceModel(const IInferenceModel&) = delete;
  IInferenceModel& operator=(const IInferenceModel&) = delete;
  IInferenceModel(IInferenceModel&&) = delete;
  IInferenceModel& operator=(IInferenceModel&&) = delete;

  // Runs one inference. Inputs are bound by name; outputs are returned in model order.
  // Not thread-safe: use one model instance per worker thread.
  virtual std::vector<Tensor> run(const std::vector<NamedTensor>& inputs) = 0;

  // True when the model only accepts the exact input shapes it was built with (NPUs). Engines
  // with variable-size inputs (OCR) then pad to a fixed size instead of adapting the width.
  [[nodiscard]] virtual bool has_static_input_shapes() const noexcept { return false; }
};

struct BackendOptions {
  // "auto" (default): the backend that owns the model file's extension. Or a registered name
  // ("openvino", "rknn", ...).
  std::string backend{"auto"};
  std::string device{"CPU"};  // OpenVINO device string: CPU, GPU, AUTO
  int threads{4};
  // OpenVINO: fixes input dimensions at load time (name -> shape). Needed for the detectors, whose
  // exported graph has symbolic dims that the CPU plugin cannot compile (dynamic-rank Squeeze).
  std::map<std::string, std::vector<std::size_t>> input_shapes;
};

// How to load one kind of model.
struct BackendDescriptor {
  std::string name;             // "openvino"
  std::string model_extension;  // ".onnx"
  int priority{0};              // "auto" prefers the highest priority whose model file exists
  std::function<std::unique_ptr<IInferenceModel>(const std::string& path, const BackendOptions&)>
      load;
};

// The backends available to a program. Open for extension: add() a descriptor; nothing else
// changes.
class BackendRegistry {
 public:
  // Adds a backend; a descriptor with the same name replaces the earlier one.
  void add(BackendDescriptor descriptor);

  [[nodiscard]] bool available(std::string_view name) const;
  [[nodiscard]] std::vector<std::string> names() const;  // registration order

  // Model file for `stem` (e.g. "stage1_vehicle") in `dir`:
  //   explicit backend -> dir/stem + that backend's extension;
  //   "auto"           -> the highest-priority backend whose file exists, else the lowest-priority
  //                       backend's file (so the error names a file the default backend would
  //                       read).
  // Throws InferenceError when the backend is not registered or nothing is registered.
  [[nodiscard]] std::string resolve_model_file(const std::string& dir, const std::string& stem,
                                               std::string_view backend) const;

  // Loads a model with `options.backend` ("auto": chosen by the file extension).
  // Throws InferenceError when the file is missing, the backend is not registered, or loading
  // fails.
  [[nodiscard]] std::unique_ptr<IInferenceModel> load(const std::string& path,
                                                      const BackendOptions& options) const;

 private:
  [[nodiscard]] const BackendDescriptor& get(std::string_view name) const;

  std::vector<BackendDescriptor> backends_;
};

// The backends compiled into this binary (OpenVINO and/or RKNN; the one place that knows which).
[[nodiscard]] const BackendRegistry& default_backends();

// Conveniences on default_backends().
[[nodiscard]] bool backend_available(std::string_view backend);
[[nodiscard]] std::string resolve_model_file(const std::string& dir, const std::string& stem,
                                             std::string_view backend);
[[nodiscard]] std::unique_ptr<IInferenceModel> load_model(const std::string& path,
                                                          const BackendOptions& options);

// Backend entry points (defined only when the backend is compiled in).
[[nodiscard]] std::unique_ptr<IInferenceModel> load_openvino_model(const std::string& path,
                                                                   const BackendOptions& options);
[[nodiscard]] std::unique_ptr<IInferenceModel> load_rknn_model(const std::string& path,
                                                               const BackendOptions& options);

}  // namespace sentinel::infer
