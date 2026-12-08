#pragma once
// Thrown by inference backends and engines when a model cannot be loaded or run.

#include <stdexcept>

namespace sentinel::infer {

class InferenceError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

}  // namespace sentinel::infer
