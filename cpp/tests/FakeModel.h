#pragma once
// Test double for IInferenceModel: returns whatever the handler produces and records calls.

#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "BackendRegistry.h"

namespace sentinel::testing {

struct Probe {
  int calls{0};
  std::vector<infer::NamedTensor> last_inputs;
};

class FakeModel final : public infer::IInferenceModel {
 public:
  using Handler = std::function<std::vector<infer::Tensor>()>;
  FakeModel(std::shared_ptr<Probe> probe, Handler handler)
      : probe_(std::move(probe)), handler_(std::move(handler)) {}

  std::vector<infer::Tensor> run(const std::vector<infer::NamedTensor>& inputs) override {
    ++probe_->calls;
    probe_->last_inputs = inputs;
    return handler_();
  }

 private:
  std::shared_ptr<Probe> probe_;
  Handler handler_;
};

inline infer::Tensor make_tensor(std::vector<std::size_t> shape, std::vector<float> data) {
  infer::Tensor t;
  t.shape = std::move(shape);
  t.data = std::move(data);
  return t;
}

}  // namespace sentinel::testing
