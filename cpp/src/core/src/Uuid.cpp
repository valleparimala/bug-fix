#include "Uuid.h"

#include <cstdint>
#include <random>
#include <string>
#include <string_view>

namespace sentinel::core {
namespace {

// `value` as exactly `digits` lower-case hexadecimal digits (zero-padded, the low digits if it is
// wider).
std::string hex(std::uint64_t value, std::size_t digits) {
  static constexpr std::string_view kDigits = "0123456789abcdef";
  std::string out(digits, '0');
  for (std::size_t i = digits; i > 0; --i) {
    out[i - 1] = kDigits[value & 0xFU];
    value >>= 4U;
  }
  return out;
}

// splitmix64: small, well-distributed, good enough for identifiers (not for secrets).
std::uint64_t splitmix(std::uint64_t& x) {
  x += 0x9E3779B97F4A7C15ULL;
  std::uint64_t z = x;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

}  // namespace

UuidGenerator::UuidGenerator()
    : UuidGenerator((static_cast<std::uint64_t>(std::random_device{}()) << 32) ^
                    static_cast<std::uint64_t>(std::random_device{}())) {}

UuidGenerator::UuidGenerator(std::uint64_t seed) : state_{{seed, seed ^ 0xD1B54A32D192ED03ULL}} {}

std::string UuidGenerator::next() {
  std::uint64_t a = splitmix(state_[0]);
  std::uint64_t b = splitmix(state_[1]);
  a = (a & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;  // version 4
  b = (b & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;  // RFC 4122 variant
  return hex(a >> 32, 8) + "-" + hex((a >> 16) & 0xFFFFU, 4) + "-" + hex(a & 0xFFFFU, 4) + "-" +
         hex(b >> 48, 4) + "-" + hex(b & 0xFFFFFFFFFFFFULL, 12);
}

}  // namespace sentinel::core
