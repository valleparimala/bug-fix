// Backend selection through the BackendRegistry (always built), config handling of the backend
// name, and the OCR fixed-width path used by static-shape NPUs.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <opencv2/core.hpp>
#include <optional>
#include <string_view>

#include "BackendRegistry.h"
#include "Config.h"
#include "OcrEngine.h"

using namespace sentinel::infer;

namespace {

class TaggedModel final : public IInferenceModel {
 public:
  explicit TaggedModel(std::string label) : tag(std::move(label)) {}
  std::vector<Tensor> run(const std::vector<NamedTensor>&) override { return {}; }
  std::string tag;
};

// A registry with two made-up backends, to show that backends plug in without any other change.
BackendRegistry fake_registry() {
  BackendRegistry r;
  r.add({"cpu-fake", ".onnx", 0, [](const std::string& path, const BackendOptions&) {
           return std::make_unique<TaggedModel>("cpu-fake:" + path);
         }});
  r.add({"npu-fake", ".npu", 10, [](const std::string& path, const BackendOptions&) {
           return std::make_unique<TaggedModel>("npu-fake:" + path);
         }});
  return r;
}

std::string tag_of(const std::unique_ptr<IInferenceModel>& m) {
  return dynamic_cast<TaggedModel&>(*m).tag;
}

std::filesystem::path temp_dir(const std::string& name) {
  const auto dir = std::filesystem::temp_directory_path() / name;
  std::filesystem::create_directories(dir);
  return dir;
}

}  // namespace

TEST(BackendRegistry, ExplicitBackendsPickTheirFileExtension) {
  const BackendRegistry r = fake_registry();
  EXPECT_EQ(r.resolve_model_file("m", "ocr_rec", "cpu-fake"),
            (std::filesystem::path("m") / "ocr_rec.onnx").string());
  EXPECT_EQ(r.resolve_model_file("m", "ocr_rec", "npu-fake"),
            (std::filesystem::path("m") / "ocr_rec.npu").string());
}

TEST(BackendRegistry, AutoPrefersTheHighestPriorityBackendWhoseFileExists) {
  const BackendRegistry r = fake_registry();
  const auto dir = temp_dir("sentinel_registry_auto");
  std::ofstream(dir / "x.onnx") << "a";
  EXPECT_EQ(r.resolve_model_file(dir.string(), "x", "auto"), (dir / "x.onnx").string());
  std::ofstream(dir / "x.npu") << "b";
  EXPECT_EQ(r.resolve_model_file(dir.string(), "x", "auto"), (dir / "x.npu").string());
  // Nothing exists: the lowest-priority (default) backend's name, so the error mentions that file.
  EXPECT_EQ(r.resolve_model_file(dir.string(), "absent", "auto"), (dir / "absent.onnx").string());
  std::filesystem::remove_all(dir);
}

TEST(BackendRegistry, LoadDispatchesByNameOrByFileExtension) {
  const BackendRegistry r = fake_registry();
  BackendOptions by_name;
  by_name.backend = "npu-fake";
  EXPECT_EQ(tag_of(r.load("any.bin", by_name)), "npu-fake:any.bin");
  const BackendOptions automatic;  // "auto"
  EXPECT_EQ(tag_of(r.load("m/x.npu", automatic)), "npu-fake:m/x.npu");
  EXPECT_EQ(tag_of(r.load("m/x.ONNX", automatic)), "cpu-fake:m/x.ONNX");
  EXPECT_EQ(tag_of(r.load("m/x.unknown", automatic)), "cpu-fake:m/x.unknown");
}

TEST(BackendRegistry, AnUnregisteredBackendIsAClearError) {
  const BackendRegistry r = fake_registry();
  BackendOptions o;
  o.backend = "tensorrt";
  try {
    (void)r.load("x.engine", o);
    FAIL() << "expected InferenceError";
  } catch (const InferenceError& e) {
    const std::string msg = e.what();
    EXPECT_NE(msg.find("tensorrt"), std::string::npos) << msg;
    EXPECT_NE(msg.find("not compiled"), std::string::npos) << msg;
    EXPECT_NE(msg.find("cpu-fake"), std::string::npos) << "lists what is available: " << msg;
  }
  EXPECT_THROW((void)r.resolve_model_file("m", "x", "tensorrt"), InferenceError);
  EXPECT_THROW((void)BackendRegistry{}.resolve_model_file("m", "x", "auto"), InferenceError);
  EXPECT_THROW((void)BackendRegistry{}.load("x.onnx", BackendOptions{}), InferenceError);
}

TEST(BackendRegistry, ReRegisteringANameReplacesIt) {
  BackendRegistry r = fake_registry();
  r.add({"cpu-fake", ".bin", 0, [](const std::string&, const BackendOptions&) {
           return std::make_unique<TaggedModel>("replaced");
         }});
  EXPECT_EQ(r.names(), (std::vector<std::string>{"cpu-fake", "npu-fake"}));
  BackendOptions o;
  o.backend = "cpu-fake";
  EXPECT_EQ(tag_of(r.load("p", o)), "replaced");
}

TEST(ModelLoader, MissingFileIsAnInferenceError) {
  const BackendOptions o;
  EXPECT_THROW((void)load_model("definitely_missing.onnx", o), InferenceError);
}

TEST(ModelLoader, DefaultBackendsMatchTheBuild) {
#ifdef SENTINEL_HAVE_OPENVINO
  EXPECT_TRUE(backend_available("openvino"));
#else
  EXPECT_FALSE(backend_available("openvino"));
#endif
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

TEST(Config, InferenceBackendNameIsOpenAndCheckedAtModelLoad) {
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
  EXPECT_EQ(with("some-new-backend").inference_backend, "some-new-backend");
  EXPECT_THROW((void)with(""), sentinel::core::ConfigError);
}

TEST(OcrPreprocess, FixedWidthIsHonouredForNarrowAndWidePlates) {
  const cv::Mat narrow(48, 96, CV_8UC3, cv::Scalar(10, 20, 30));
  const cv::Mat wide(48, 960, CV_8UC3, cv::Scalar(10, 20, 30));
  EXPECT_EQ(preprocess_ocr(narrow, 320).shape, (std::vector<std::size_t>{1, 3, 48, 320}));
  EXPECT_EQ(preprocess_ocr(wide, 320).shape, (std::vector<std::size_t>{1, 3, 48, 320}));
  // Dynamic mode still adapts the width (unchanged behaviour).
  EXPECT_EQ(preprocess_ocr(wide).shape, (std::vector<std::size_t>{1, 3, 48, 960}));
}
