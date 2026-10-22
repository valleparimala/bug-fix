#pragma once
// Phase 4: inference backend interface. The OpenVINO implementation is first; an RKNN one
// (Phase 7) plugs in behind the same interface, so engines and pipeline never change.

#include <map>
#include <memory>
#include <stdexcept>
#include <string>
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
};

struct BackendOptions {
  std::string device{"CPU"};  // OpenVINO device string: CPU, GPU, AUTO
  int threads{4};
  // Fixes input dimensions at load time (name -> shape). Needed for the detectors, whose
  // exported graph has symbolic dims that the CPU plugin cannot compile (dynamic-rank Squeeze).
  std::map<std::string, std::vector<std::size_t>> input_shapes;
};

// Loads an ONNX (or OpenVINO IR) model with the OpenVINO runtime.
// Throws InferenceError when the file is missing or the model cannot be compiled.
[[nodiscard]] std::unique_ptr<IInferenceModel> load_openvino_model(const std::string& path,
                                                                   const BackendOptions& options);

}  // namespace sentinel::infer
