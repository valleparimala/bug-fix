#pragma once
// OpenVINO backend (Intel CPU / iGPU, .onnx files). The OpenVINO objects live in Impl (pimpl), so
// no other file includes the OpenVINO headers. Loaded through BackendRegistry ("openvino").

#include <memory>
#include <string>
#include <vector>

#include "BackendRegistry.h"
#include "IInferenceModel.h"

namespace sentinel::infer {

class OpenVinoModel final : public IInferenceModel {
 public:
  // Reads and compiles the model. Throws InferenceError when that fails.
  OpenVinoModel(const std::string& path, const BackendOptions& options);
  ~OpenVinoModel() override;

  OpenVinoModel(const OpenVinoModel&) = delete;
  OpenVinoModel& operator=(const OpenVinoModel&) = delete;
  OpenVinoModel(OpenVinoModel&&) = delete;
  OpenVinoModel& operator=(OpenVinoModel&&) = delete;

  std::vector<Tensor> run(const std::vector<NamedTensor>& inputs) override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace sentinel::infer
