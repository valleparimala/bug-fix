// Backend selection (always built) and the OCR fixed-width path used by static-shape NPUs.

#include <gtest/gtest.h>

#include <filesystem>
#include <opencv2/core.hpp>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "core/Config.hpp"
#include "infer/InferenceModel.hpp"
#include "infer/OcrEngine.hpp"

using namespace sentinel::infer;

TEST(ModelLoader, ExplicitBackendsPickTheirFileExtension) {
  EXPECT_EQ(resolve_model_file("m", "ocr_rec", "openvino"),
            (std::filesystem::path("m") / "ocr_rec.onnx").string());
  EXPECT_EQ(resolve_model_file("m", "ocr_rec", "rknn"),
            (std::filesystem::path("m") / "ocr_rec.rknn").string());
}

TEST(ModelLoader, AutoFallsBackToOnnxWhenNoRknnFileExists) {
  EXPECT_EQ(resolve_model_file("no_such_dir", "x", "auto"),
            (std::filesystem::path("no_such_dir") / "x.onnx").string());
}

TEST(ModelLoader, UnknownBackendIsRejected) {
  EXPECT_THROW((void)resolve_model_file("m", "x", "tensorrt"), std::invalid_argument);
  BackendOptions o;
  o.backend = "tensorrt";
  EXPECT_THROW((void)load_model("x.onnx", o), InferenceError);
}

TEST(ModelLoader, MissingFileIsAnInferenceError) {
  const BackendOptions o;
  EXPECT_THROW((void)load_model("definitely_missing.onnx", o), InferenceError);
}

TEST(ModelLoader, AvailabilityMatchesTheBuild) {
#ifdef SENTINEL_HAVE_RKNN
  EXPECT_TRUE(backend_available("rknn"));
#else
  EXPECT_FALSE(backend_available("rknn"));
  BackendOptions o;
  o.backend = "rknn";
  try {
    (void)load_model("x.rknn", o);
    FAIL() << "expected InferenceError";
  } catch (const InferenceError& e) {
    EXPECT_NE(std::string(e.what()).find("not compiled"), std::string::npos);
  }
#endif
  EXPECT_FALSE(backend_available("nonsense"));
}

TEST(Config, InferenceBackendIsValidated) {
  using sentinel::core::AppConfig;
  const auto with = [](const std::string& value) {
    return AppConfig::from_env([&](std::string_view key) -> std::optional<std::string> {
      if (key == "RABBITMQ_URL") return "amqp://x";
      if (key == "INFERENCE_BACKEND") return value;
      return std::nullopt;
    });
  };
  EXPECT_EQ(AppConfig{}.inference_backend, "auto");
  EXPECT_EQ(with("rknn").inference_backend, "rknn");
  EXPECT_THROW((void)with("cuda"), std::exception);
}

TEST(OcrPreprocess, FixedWidthIsHonouredForNarrowAndWidePlates) {
  const cv::Mat narrow(48, 96, CV_8UC3, cv::Scalar(10, 20, 30));
  const cv::Mat wide(48, 960, CV_8UC3, cv::Scalar(10, 20, 30));
  EXPECT_EQ(preprocess_ocr(narrow, 320).shape, (std::vector<std::size_t>{1, 3, 48, 320}));
  EXPECT_EQ(preprocess_ocr(wide, 320).shape, (std::vector<std::size_t>{1, 3, 48, 320}));
  // Dynamic mode still adapts the width (unchanged behaviour).
  EXPECT_EQ(preprocess_ocr(wide).shape, (std::vector<std::size_t>{1, 3, 48, 960}));
}
