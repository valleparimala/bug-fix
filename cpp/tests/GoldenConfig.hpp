#pragma once
// Builds an AppConfig from the override map a golden scenario was generated with
// (e.g. {"plate_relock_ratio": 0.5}), through the same environment path production uses.

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

#include "core/Config.hpp"

namespace sentinel::testing {

inline core::AppConfig golden_config(const nlohmann::json& overrides) {
  return core::AppConfig::from_env([&](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    std::string key(name);
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!overrides.contains(key)) return std::nullopt;
    const auto& v = overrides[key];
    if (v.is_null()) return std::nullopt;  // Optional[...] = None in the Python config
    if (v.is_string()) return v.get<std::string>();
    return v.dump();  // numbers round-trip exactly, booleans become true / false
  });
}

}  // namespace sentinel::testing
