#pragma once
// One loaded neural network. OpenVINO (infer/backends/OpenVinoModel) and RKNN
// (infer/backends/RknnModel) implement it; engines and the pipeline only see this, so moving to the
// RK3588 board changes a setting and a model file, not code.

#include <vector>

#include "Tensor.h"

namespace sentinel::infer {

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

}  // namespace sentinel::infer
