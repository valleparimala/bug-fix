#pragma once
// Inference backend interface. Engines and the pipeline only see this; OpenVINO (Intel CPU/iGPU,
// ONNX files) and RKNN (Rockchip NPU, .rknn files) are interchangeable implementations chosen at
// start-up, so moving to the RK3588 board changes a setting and a model file, not code.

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
  // "auto" (default): by file extension (.rknn -> rknn, anything else -> openvino).
  // Explicit values: "openvino", "rknn".
  std::string backend{"auto"};
  std::string device{"CPU"};  // OpenVINO device string: CPU, GPU, AUTO
  int threads{4};
  // OpenVINO: fixes input dimensions at load time (name -> shape). Needed for the detectors, whose
  // exported graph has symbolic dims that the CPU plugin cannot compile (dynamic-rank Squeeze).
  std::map<std::string, std::vector<std::size_t>> input_shapes;
};

// True when `backend` ("openvino" / "rknn") was compiled into this binary.
[[nodiscard]] bool backend_available(std::string_view backend);

// Model file for `stem` (e.g. "stage1_vehicle") in `dir`:
//   "openvino" -> dir/stem.onnx;  "rknn" -> dir/stem.rknn;
//   "auto"     -> dir/stem.rknn when the rknn backend is compiled in and the file exists,
//                 otherwise dir/stem.onnx.
// Throws std::invalid_argument for an unknown backend name.
[[nodiscard]] std::string resolve_model_file(const std::string& dir, const std::string& stem,
                                             std::string_view backend);

// Loads a model with the backend selected by `options.backend` (see above).
// Throws InferenceError when the file is missing, the backend is not compiled in, or loading fails.
[[nodiscard]] std::unique_ptr<IInferenceModel> load_model(const std::string& path,
                                                          const BackendOptions& options);

// Backend-specific loaders (defined only when the backend is compiled in).
[[nodiscard]] std::unique_ptr<IInferenceModel> load_openvino_model(const std::string& path,
                                                                   const BackendOptions& options);
[[nodiscard]] std::unique_ptr<IInferenceModel> load_rknn_model(const std::string& path,
                                                               const BackendOptions& options);

}  // namespace sentinel::infer
