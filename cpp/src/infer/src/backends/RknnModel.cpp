// Rockchip NPU backend (RK3588 / RK3568 ...) on the RKNN runtime (librknnrt).
// Compiled only with -DSENTINEL_WITH_RKNN=ON. Models are .rknn files built by
// scripts/export_rknn.py with fixed input shapes; float inputs are passed as FP32 NCHW and
// converted by the runtime, and outputs are returned as float (the runtime de-quantises INT8
// models).

#include "backends/RknnModel.h"

#include <rknn_api.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

#include "BackendRegistry.h"

namespace sentinel::infer {
namespace {

std::string rknn_error(int code) {
  switch (code) {
    case RKNN_ERR_FAIL:
      return "execution failed";
    case RKNN_ERR_TIMEOUT:
      return "timeout";
    case RKNN_ERR_DEVICE_UNAVAILABLE:
      return "NPU device unavailable";
    case RKNN_ERR_MALLOC_FAIL:
      return "out of memory";
    case RKNN_ERR_PARAM_INVALID:
      return "invalid parameter";
    case RKNN_ERR_MODEL_INVALID:
      return "invalid model";
    case RKNN_ERR_CTX_INVALID:
      return "invalid context";
    case RKNN_ERR_INPUT_INVALID:
      return "invalid input";
    case RKNN_ERR_OUTPUT_INVALID:
      return "invalid output";
    case RKNN_ERR_DEVICE_UNMATCH:
      return "driver / runtime version mismatch";
    case RKNN_ERR_TARGET_PLATFORM_UNMATCH:
      return "model built for a different platform";
    default:
      return "error code " + std::to_string(code);
  }
}

void check(int rc, const char* what, const std::string& path) {
  if (rc != RKNN_SUCC) {
    throw InferenceError(std::string("RKNN ") + what + " failed for '" + path +
                         "': " + rknn_error(rc));
  }
}

}  // namespace

class RknnModel::Impl {
 public:
  explicit Impl(const std::string& path) : path_(path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      throw InferenceError("model file not found: " + path);
    }
    std::vector<char> blob((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (blob.empty()) {
      throw InferenceError("model file is empty: " + path);
    }

    // The runtime copies the model during init, so `blob` may go out of scope afterwards.
    check(rknn_init(&ctx_, blob.data(), static_cast<uint32_t>(blob.size()), 0, nullptr), "init",
          path_);
    try {
      rknn_input_output_num io{};
      check(rknn_query(ctx_, RKNN_QUERY_IN_OUT_NUM, &io, sizeof io), "query(in/out)", path_);
      inputs_ = query_attrs(RKNN_QUERY_INPUT_ATTR, io.n_input);
      input_staging_.resize(inputs_.size());
      outputs_ = query_attrs(RKNN_QUERY_OUTPUT_ATTR, io.n_output);
    } catch (...) {
      rknn_destroy(ctx_);
      throw;
    }
  }

  ~Impl() { rknn_destroy(ctx_); }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
  Impl(Impl&&) = delete;
  Impl& operator=(Impl&&) = delete;

  std::vector<Tensor> run(const std::vector<NamedTensor>& named) {
    std::vector<rknn_input> in(inputs_.size());
    std::vector<bool> bound(inputs_.size(), false);
    for (const NamedTensor& t : named) {
      const std::size_t idx = input_index(t.name);
      if (bound[idx]) {
        throw InferenceError("input '" + t.name + "' given twice");
      }
      if (t.tensor.data.size() != inputs_[idx].n_elems) {
        throw InferenceError("input '" + t.name + "' has " + std::to_string(t.tensor.data.size()) +
                             " values, the model expects " + std::to_string(inputs_[idx].n_elems) +
                             " (static shape)");
      }
      rknn_input& slot = in[idx];
      std::memset(&slot, 0, sizeof slot);
      slot.index = static_cast<uint32_t>(idx);
      // The runtime API takes a non-const pointer (it only reads): stage a copy instead of casting.
      input_staging_[idx] = t.tensor.data;
      slot.buf = input_staging_[idx].data();
      slot.size = static_cast<uint32_t>(t.tensor.data.size() * sizeof(float));
      slot.pass_through = 0;
      slot.type = RKNN_TENSOR_FLOAT32;
      slot.fmt = RKNN_TENSOR_NCHW;
      bound[idx] = true;
    }
    for (std::size_t i = 0; i < bound.size(); ++i) {
      if (!bound[i]) {
        throw InferenceError("missing input '" + std::string(inputs_[i].name) + "'");
      }
    }

    check(rknn_inputs_set(ctx_, static_cast<uint32_t>(in.size()), in.data()), "inputs_set", path_);
    check(rknn_run(ctx_, nullptr), "run", path_);

    std::vector<rknn_output> out(outputs_.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
      std::memset(&out[i], 0, sizeof out[i]);
      out[i].index = static_cast<uint32_t>(i);
      out[i].want_float = 1;  // de-quantised float32
    }
    check(rknn_outputs_get(ctx_, static_cast<uint32_t>(out.size()), out.data(), nullptr),
          "outputs_get", path_);

    std::vector<Tensor> result;
    result.reserve(out.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
      Tensor t;
      std::copy_n(outputs_[i].dims, std::min<uint32_t>(outputs_[i].n_dims, RKNN_MAX_DIMS),
                  std::back_inserter(t.shape));
      t.data.resize(out[i].size / sizeof(float));
      std::memcpy(t.data.data(), out[i].buf, t.data.size() * sizeof(float));
      result.push_back(std::move(t));
    }
    rknn_outputs_release(ctx_, static_cast<uint32_t>(out.size()),
                         out.data());  // buffers are runtime-owned
    return result;
  }

 private:
  std::vector<rknn_tensor_attr> query_attrs(rknn_query_cmd cmd, uint32_t count) {
    std::vector<rknn_tensor_attr> attrs(count);
    for (uint32_t i = 0; i < count; ++i) {
      std::memset(&attrs[i], 0, sizeof attrs[i]);
      attrs[i].index = i;
      check(rknn_query(ctx_, cmd, &attrs[i], sizeof attrs[i]), "query(attr)", path_);
    }
    return attrs;
  }

  // Binds by tensor name; a model whose inputs are unnamed is bound positionally.
  [[nodiscard]] std::size_t input_index(const std::string& name) const {
    for (std::size_t i = 0; i < inputs_.size(); ++i) {
      if (name == inputs_[i].name) {
        return i;
      }
    }
    if (inputs_.size() == 1 && inputs_[0].name[0] == '\0') {
      return 0;
    }
    throw InferenceError("the model has no input named '" + name + "'");
  }

  std::string path_;
  rknn_context ctx_{0};
  std::vector<rknn_tensor_attr> inputs_;
  std::vector<rknn_tensor_attr> outputs_;
  std::vector<std::vector<float>> input_staging_;  // per input, reused between runs
};

RknnModel::RknnModel(const std::string& path, const BackendOptions& /*options*/)
    : impl_(std::make_unique<Impl>(path)) {}

RknnModel::~RknnModel() = default;

std::vector<Tensor> RknnModel::run(const std::vector<NamedTensor>& inputs) {
  return impl_->run(inputs);
}

std::unique_ptr<IInferenceModel> load_rknn_model(const std::string& path,
                                                 const BackendOptions& options) {
  return std::make_unique<RknnModel>(path, options);
}

}  // namespace sentinel::infer
