#pragma once
// Phase 5: base64 (RFC 4648, standard alphabet) for the frame_data field of broker messages.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sentinel::core {

// Returns nullopt when the input contains characters outside the alphabet or has bad padding.
// ASCII whitespace is ignored (Go's encoder never emits it, but be lenient on input).
[[nodiscard]] std::optional<std::vector<unsigned char>> base64_decode(std::string_view text);

[[nodiscard]] std::string base64_encode(const unsigned char* data, std::size_t size);
[[nodiscard]] std::string base64_encode(const std::vector<unsigned char>& data);

}  // namespace sentinel::core
