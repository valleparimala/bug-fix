#include "GoldenData.h"

#include <fstream>
#include <stdexcept>
#include <string>

namespace sentinel::testing {

const nlohmann::json& golden() {
  static const nlohmann::json data = [] {
    std::ifstream in(SENTINEL_GOLDEN_PATH);
    if (!in) {
      throw std::runtime_error(std::string("cannot open golden file: ") + SENTINEL_GOLDEN_PATH);
    }
    return nlohmann::json::parse(in);
  }();
  return data;
}

}  // namespace sentinel::testing
