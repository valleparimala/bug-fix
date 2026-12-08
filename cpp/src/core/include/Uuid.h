#pragma once
// Phase 5: random (version 4) UUID strings for event ids.

#include <array>
#include <cstdint>
#include <string>

namespace sentinel::core {

// Not thread-safe by itself: each worker thread owns its generator.
class UuidGenerator {
 public:
  UuidGenerator();                             // seeded from std::random_device
  explicit UuidGenerator(std::uint64_t seed);  // deterministic, for tests
  [[nodiscard]] std::string next();            // "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx"

 private:
  std::array<std::uint64_t, 2> state_;
};

}  // namespace sentinel::core
