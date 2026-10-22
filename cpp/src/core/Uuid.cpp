#include "core/Uuid.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <random>

namespace sentinel::core {
namespace {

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
  std::array<char, 40> buf{};
  std::snprintf(buf.data(), buf.size(), "%08x-%04x-%04x-%04x-%012llx",
                static_cast<unsigned>(a >> 32), static_cast<unsigned>((a >> 16) & 0xFFFFU),
                static_cast<unsigned>(a & 0xFFFFU), static_cast<unsigned>(b >> 48),
                static_cast<unsigned long long>(b & 0xFFFFFFFFFFFFULL));
  return {buf.data()};
}

}  // namespace sentinel::core
