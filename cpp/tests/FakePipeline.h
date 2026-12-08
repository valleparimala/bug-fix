#pragma once
// A complete AlprPipeline built from fake inference models: one car always in view, a plate found
// inside its crop, OCR reading "KA01AB1234". No OpenVINO, no model files.

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "AlprPipeline.h"
#include "DetectorEngine.h"
#include "FakeModel.h"
#include "OcrEngine.h"

namespace sentinel::testing {

inline core::AppConfig fake_config() {
  return core::AppConfig::from_env([](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    return std::nullopt;
  });
}

constexpr std::size_t kFakeClasses = 17;  // 0 person, 1..15 vehicles, 16 number plate

// Detector returning one box of `cls` with `score` on every call (optionally slow).
inline std::unique_ptr<infer::DetectorEngine> fixed_box_detector(
    std::vector<float> box, std::size_t cls, float score, std::chrono::milliseconds delay = {}) {
  auto probe = std::make_shared<Probe>();
  return std::make_unique<infer::DetectorEngine>(
      std::make_unique<FakeModel>(probe,
                                  [=] {
                                    if (delay.count() > 0) std::this_thread::sleep_for(delay);
                                    std::vector<float> scores(kFakeClasses, 0.0F);
                                    scores[cls] = score;
                                    return std::vector<infer::Tensor>{
                                        make_tensor({1, 1, 4}, box),
                                        make_tensor({1, kFakeClasses, 1}, scores)};
                                  }),
      640);
}

inline std::unique_ptr<infer::OcrEngine> fixed_text_ocr(const std::string& text, float conf,
                                                        const std::filesystem::path& dict_path) {
  {
    std::ofstream out(dict_path);
    for (char c = '0'; c <= '9'; ++c) out << c << "\n";
    for (char c = 'A'; c <= 'Z'; ++c) out << c << "\n";
  }
  const std::size_t classes = 1 + 36 + 1;
  std::vector<float> probs;
  for (const char c : text) {
    std::vector<float> step(classes, 0.0F);
    const std::size_t idx =
        (c >= 'A') ? static_cast<std::size_t>(c - 'A') + 11 : static_cast<std::size_t>(c - '0') + 1;
    step[idx] = conf;
    probs.insert(probs.end(), step.begin(), step.end());
  }
  auto probe = std::make_shared<Probe>();
  return std::make_unique<infer::OcrEngine>(
      std::make_unique<FakeModel>(probe,
                                  [=] {
                                    return std::vector<infer::Tensor>{
                                        make_tensor({1, text.size(), classes}, probs)};
                                  }),
      dict_path.string());
}

// A pipeline whose clock advances `step` seconds per call (so tracks mature after a few frames).
// `detector_delay` simulates slow inference.
inline std::unique_ptr<pipeline::AlprPipeline> make_car_pipeline(
    double step = 0.5, std::chrono::milliseconds detector_delay = {}) {
  static std::atomic<int> counter{0};
  const auto dict = std::filesystem::temp_directory_path() /
                    ("sentinel_fake_dict_" + std::to_string(counter++) + ".txt");
  auto vehicles = fixed_box_detector({40, 30, 200, 150}, 1, 0.9F, detector_delay);
  auto plates = fixed_box_detector({40, 90, 100, 115}, 16, 0.9F);
  auto ids = std::make_shared<int>(0);
  auto now = std::make_shared<double>(0.0);
  return std::make_unique<pipeline::AlprPipeline>(
      fake_config(), std::move(vehicles), std::move(plates),
      fixed_text_ocr("KA01AB1234", 0.9F, dict),
      [ids] {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(++*ids));
        return std::string(buf);
      },
      [now, step] { return *now += step; });
}

}  // namespace sentinel::testing
