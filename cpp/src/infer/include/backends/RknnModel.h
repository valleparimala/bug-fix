#pragma once
// RKNN backend (Rockchip RK3588 NPU, .rknn files). The RKNN runtime context lives in Impl (pimpl),
// so no other file includes rknn_api.h. Loaded through BackendRegistry ("rknn").

#include <memory>
#include <string>
#include <vector>

#include "BackendRegistry.h"
#include "IInferenceModel.h"

namespace sentinel::infer {

class RknnModel final : public IInferenceModel {
 public:
  // Loads the model file into the NPU runtime. Throws InferenceError when that fails.
  RknnModel(const std::string& path, const BackendOptions& options);
  ~RknnModel() override;

  RknnModel(const RknnModel&) = delete;
  RknnModel& operator=(const RknnModel&) = delete;
  RknnModel(RknnModel&&) = delete;
  RknnModel& operator=(RknnModel&&) = delete;

  // The NPU only accepts the exact input shapes the model was built with.
  [[nodiscard]] bool has_static_input_shapes() const noexcept override { return true; }

  std::vector<Tensor> run(const std::vector<NamedTensor>& inputs) override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace sentinel::infer
