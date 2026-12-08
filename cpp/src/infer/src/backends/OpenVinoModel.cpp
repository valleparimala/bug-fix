#include "backends/OpenVinoModel.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <openvino/openvino.hpp>
#include <utility>

#include "BackendRegistry.h"

namespace sentinel::infer {

class OpenVinoModel::Impl {
 public:
  Impl(const std::string& path, const BackendOptions& options) {
    try {
      const std::shared_ptr<ov::Model> model = core_.read_model(path);
      if (!options.input_shapes.empty()) {
        std::map<std::string, ov::PartialShape> shapes;
        for (const auto& [name, dims] : options.input_shapes) {
          shapes.emplace(name, ov::PartialShape(ov::Shape(dims.begin(), dims.end())));
        }
        model->reshape(shapes);
      }
      compiled_ =
          core_.compile_model(model, options.device, ov::inference_num_threads(options.threads),
                              ov::hint::performance_mode(ov::hint::PerformanceMode::LATENCY));
      request_ = compiled_.create_infer_request();
    } catch (const std::exception& e) {
      throw InferenceError("OpenVINO failed to load '" + path + "': " + e.what());
    }
  }

  std::vector<Tensor> run(const std::vector<NamedTensor>& inputs) {
    try {
      for (const NamedTensor& in : inputs) {
        ov::Tensor t(ov::element::f32, ov::Shape(in.tensor.shape.begin(), in.tensor.shape.end()));
        if (t.get_size() != in.tensor.data.size()) {
          throw InferenceError("input '" + in.name + "': shape does not match data size");
        }
        std::memcpy(t.data<float>(), in.tensor.data.data(), in.tensor.data.size() * sizeof(float));
        request_.set_tensor(in.name, t);
      }
      request_.infer();

      std::vector<Tensor> outputs;
      for (std::size_t i = 0; i < compiled_.outputs().size(); ++i) {
        ov::Tensor o = request_.get_output_tensor(i);
        Tensor out;
        const ov::Shape shape = o.get_shape();
        out.shape.assign(shape.begin(), shape.end());
        if (o.get_element_type() == ov::element::f32) {
          out.data.resize(o.get_size());
          std::copy_n(o.data<float>(), o.get_size(), out.data.begin());
        } else {
          out.data.clear();  // non-float outputs (e.g. int counts) are not needed by the engines
        }
        outputs.push_back(std::move(out));
      }
      return outputs;
    } catch (const InferenceError&) {
      throw;
    } catch (const std::exception& e) {
      throw InferenceError(std::string("OpenVINO inference failed: ") + e.what());
    }
  }

 private:
  ov::Core core_;
  ov::CompiledModel compiled_;
  ov::InferRequest request_;
};

OpenVinoModel::OpenVinoModel(const std::string& path, const BackendOptions& options)
    : impl_(std::make_unique<Impl>(path, options)) {}

OpenVinoModel::~OpenVinoModel() = default;

std::vector<Tensor> OpenVinoModel::run(const std::vector<NamedTensor>& inputs) {
  return impl_->run(inputs);
}

std::unique_ptr<IInferenceModel> load_openvino_model(const std::string& path,
                                                     const BackendOptions& options) {
  if (!std::ifstream(path).good()) {
    throw InferenceError("model file not found: " + path);
  }
  return std::make_unique<OpenVinoModel>(path, options);
}

}  // namespace sentinel::infer
