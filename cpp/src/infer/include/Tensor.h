#pragma once
// Phase 4: plain float tensor that owns its storage (the only data type crossing the backend
// boundary, so engines do not depend on any inference runtime).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sentinel::infer {

struct Tensor {
  std::vector<std::size_t> shape;
  std::vector<float> data;

  [[nodiscard]] std::size_t element_count() const noexcept {
    std::size_t n = shape.empty() ? 0 : 1;
    for (const std::size_t d : shape) {
      n *= d;
    }
    return n;
  }
};

struct NamedTensor {
  std::string name;
  Tensor tensor;
};

}  // namespace sentinel::infer
