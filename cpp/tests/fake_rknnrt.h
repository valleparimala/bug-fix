#pragma once
// Control surface of the RKNN runtime test double (fake_rknnrt.cpp). It records what the backend
// does so tests can check it without an NPU: bindings, shapes and resource lifetimes.

#include <cstdint>
#include <string>
#include <vector>

namespace sentinel::fake_rknn {

struct FakeTensor {
  std::string name;
  std::vector<uint32_t> dims;
};

struct State {
  // Model description returned by rknn_query.
  std::vector<FakeTensor> inputs;
  std::vector<FakeTensor> outputs;
  // Failure injection: return this code from the named call (0 = succeed).
  int init_rc{0};
  int run_rc{0};
  int outputs_get_rc{0};
  // Observations.
  int live_contexts{0};
  int live_output_buffers{0};
  int runs{0};
  std::vector<std::string> bound_input_order;  // index sequence of the last rknn_inputs_set
  std::vector<float> last_input0;              // copy of the first input's data
  uint32_t last_input_type{0};
  uint32_t last_input_fmt{0};
  uint8_t last_want_float{0};
};

State& state();  // process-wide; reset() before each test
void reset();

}  // namespace sentinel::fake_rknn
