// Test double for librknnrt: same C API, in-memory behaviour. Each output tensor is filled with
// (input0[0] + output index), so tests can tell which input reached the "model".

#include "fake_rknnrt.h"

#include <rknn_api.h>

#include <cstdlib>
#include <cstring>

namespace sentinel::fake_rknn {
State& state() {
  static State s;
  return s;
}
void reset() { state() = State{}; }
}  // namespace sentinel::fake_rknn

using sentinel::fake_rknn::FakeTensor;
using sentinel::fake_rknn::state;

namespace {

void fill_attr(rknn_tensor_attr* a, const FakeTensor& t) {
  uint32_t elems = 1;
  a->n_dims = static_cast<uint32_t>(t.dims.size());
  for (uint32_t i = 0; i < a->n_dims; ++i) {
    a->dims[i] = t.dims[i];
    elems *= t.dims[i];
  }
  std::strncpy(a->name, t.name.c_str(), RKNN_MAX_NAME_LEN - 1);
  a->name[RKNN_MAX_NAME_LEN - 1] = '\0';
  a->n_elems = elems;
  a->size = elems * sizeof(float);
}

}  // namespace

extern "C" {

int rknn_init(rknn_context* context, void* model, uint32_t size, uint32_t, rknn_init_extend*) {
  auto& s = state();
  if (s.init_rc != 0) return s.init_rc;
  if (model == nullptr || size == 0) return RKNN_ERR_PARAM_INVALID;
  ++s.live_contexts;
  *context = static_cast<rknn_context>(s.live_contexts);
  return RKNN_SUCC;
}

int rknn_destroy(rknn_context) {
  --state().live_contexts;
  return RKNN_SUCC;
}

int rknn_query(rknn_context, rknn_query_cmd cmd, void* info, uint32_t) {
  auto& s = state();
  switch (cmd) {
    case RKNN_QUERY_IN_OUT_NUM: {
      auto* io = static_cast<rknn_input_output_num*>(info);
      io->n_input = static_cast<uint32_t>(s.inputs.size());
      io->n_output = static_cast<uint32_t>(s.outputs.size());
      return RKNN_SUCC;
    }
    case RKNN_QUERY_INPUT_ATTR: {
      auto* a = static_cast<rknn_tensor_attr*>(info);
      if (a->index >= s.inputs.size()) return RKNN_ERR_PARAM_INVALID;
      fill_attr(a, s.inputs[a->index]);
      return RKNN_SUCC;
    }
    case RKNN_QUERY_OUTPUT_ATTR: {
      auto* a = static_cast<rknn_tensor_attr*>(info);
      if (a->index >= s.outputs.size()) return RKNN_ERR_PARAM_INVALID;
      fill_attr(a, s.outputs[a->index]);
      return RKNN_SUCC;
    }
    default:
      return RKNN_ERR_PARAM_INVALID;
  }
}

int rknn_inputs_set(rknn_context, uint32_t n_inputs, rknn_input inputs[]) {
  auto& s = state();
  s.bound_input_order.clear();
  for (uint32_t i = 0; i < n_inputs; ++i) {
    if (inputs[i].index >= s.inputs.size()) return RKNN_ERR_INPUT_INVALID;
    s.bound_input_order.push_back(s.inputs[inputs[i].index].name);
  }
  if (n_inputs > 0) {
    const auto* f = static_cast<const float*>(inputs[0].buf);
    s.last_input0.assign(f, f + inputs[0].size / sizeof(float));
    s.last_input_type = inputs[0].type;
    s.last_input_fmt = inputs[0].fmt;
  }
  return RKNN_SUCC;
}

int rknn_run(rknn_context, rknn_run_extend*) {
  auto& s = state();
  if (s.run_rc != 0) return s.run_rc;
  ++s.runs;
  return RKNN_SUCC;
}

int rknn_outputs_get(rknn_context, uint32_t n_outputs, rknn_output outputs[], rknn_output_extend*) {
  auto& s = state();
  if (s.outputs_get_rc != 0) return s.outputs_get_rc;
  const float base = s.last_input0.empty() ? 0.0F : s.last_input0[0];
  for (uint32_t i = 0; i < n_outputs; ++i) {
    s.last_want_float = outputs[i].want_float;
    uint32_t elems = 1;
    for (const uint32_t d : s.outputs[i].dims) elems *= d;
    auto* buf = static_cast<float*>(std::malloc(elems * sizeof(float)));
    for (uint32_t k = 0; k < elems; ++k) buf[k] = base + static_cast<float>(i);
    outputs[i].buf = buf;
    outputs[i].size = elems * static_cast<uint32_t>(sizeof(float));
    ++s.live_output_buffers;
  }
  return RKNN_SUCC;
}

int rknn_outputs_release(rknn_context, uint32_t n_outputs, rknn_output outputs[]) {
  for (uint32_t i = 0; i < n_outputs; ++i) {
    std::free(outputs[i].buf);
    outputs[i].buf = nullptr;
    --state().live_output_buffers;
  }
  return RKNN_SUCC;
}

}  // extern "C"
