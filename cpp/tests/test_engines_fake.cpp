// Engine tests with a fake inference model: no OpenVINO and no model files needed, so they run in
// CI and under the sanitizers (OpenVINO's threading library refuses to load under ASan).

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <opencv2/core.hpp>

#include "infer/DetectorEngine.hpp"
#include "infer/OcrEngine.hpp"

using namespace sentinel::infer;

namespace {

// What the tests can observe about the model the engine owns.
struct Probe {
  int calls{0};
  std::vector<NamedTensor> last_inputs;
};

class FakeModel final : public IInferenceModel {
 public:
  using Handler = std::function<std::vector<Tensor>()>;
  FakeModel(std::shared_ptr<Probe> probe, Handler handler)
      : probe_(std::move(probe)), handler_(std::move(handler)) {}

  std::vector<Tensor> run(const std::vector<NamedTensor>& inputs) override {
    ++probe_->calls;
    probe_->last_inputs = inputs;
    return handler_();
  }

 private:
  std::shared_ptr<Probe> probe_;
  Handler handler_;
};

Tensor make_tensor(std::vector<std::size_t> shape, std::vector<float> data) {
  Tensor t;
  t.shape = std::move(shape);
  t.data = std::move(data);
  return t;
}

}  // namespace

TEST(DetectorEngineFake, AppliesNmsClipsAndDropsTinyAndLowScoreBoxes) {
  auto probe = std::make_shared<Probe>();
  // 4 candidate boxes (image is 200 x 100), 2 classes.
  const Tensor boxes =
      make_tensor({1, 4, 4}, {10, 10, 60, 60,    // class 0, strong
                              12, 12, 62, 62,    // class 0, overlaps box 0 -> suppressed
                              -20, -20, 40, 40,  // class 1, partly outside -> clipped
                              50, 50, 53, 53});  // class 1, 3 px wide -> too small
  const Tensor scores = make_tensor({1, 2, 4}, {0.90F, 0.80F, 0.00F, 0.00F,    // class 0
                                                0.00F, 0.00F, 0.70F, 0.60F});  // class 1
  DetectorEngine engine(
      std::make_unique<FakeModel>(probe, [&] { return std::vector<Tensor>{boxes, scores}; }), 640);

  const cv::Mat frame(100, 200, CV_8UC3, cv::Scalar(10, 20, 30));
  const std::vector<RawBox> out = engine.predict(frame, 0.5);

  ASSERT_EQ(out.size(), 2U);
  EXPECT_EQ(out[0].cls_id, 0);
  EXPECT_EQ(out[0].x1, 10);
  EXPECT_EQ(out[0].y2, 60);
  EXPECT_NEAR(out[0].conf, 0.9, 1e-6);
  EXPECT_EQ(out[1].cls_id, 1);
  EXPECT_EQ(out[1].x1, 0) << "negative coordinates are clipped to the image";
  EXPECT_EQ(out[1].y1, 0);
  EXPECT_EQ(out[1].x2, 40);

  ASSERT_EQ(probe->calls, 1);
  ASSERT_EQ(probe->last_inputs.size(), 2U);
  EXPECT_EQ(probe->last_inputs[0].name, "image");
  EXPECT_EQ(probe->last_inputs[0].tensor.shape, (std::vector<std::size_t>{1, 3, 640, 640}));
  EXPECT_EQ(probe->last_inputs[1].name, "scale_factor");
  // scale_factor = [target / height, target / width] = [6.4, 3.2]
  EXPECT_NEAR(probe->last_inputs[1].tensor.data[0], 6.4F, 1e-5);
  EXPECT_NEAR(probe->last_inputs[1].tensor.data[1], 3.2F, 1e-5);
}

TEST(DetectorEngineFake, ThresholdFiltersByConfidence) {
  auto probe = std::make_shared<Probe>();
  const Tensor boxes = make_tensor({1, 1, 4}, {10, 10, 60, 60});
  const Tensor scores = make_tensor({1, 1, 1}, {0.55F});
  DetectorEngine engine(
      std::make_unique<FakeModel>(probe, [&] { return std::vector<Tensor>{boxes, scores}; }), 640);
  const cv::Mat frame(100, 200, CV_8UC3);
  EXPECT_EQ(engine.predict(frame, 0.5).size(), 1U);
  EXPECT_TRUE(engine.predict(frame, 0.6).empty());
}

TEST(DetectorEngineFake, TinyImagesSkipTheModel) {
  auto probe = std::make_shared<Probe>();
  DetectorEngine engine(std::make_unique<FakeModel>(probe, [] { return std::vector<Tensor>{}; }),
                        640);
  EXPECT_TRUE(engine.predict(cv::Mat(9, 200, CV_8UC3), 0.1).empty());
  EXPECT_TRUE(engine.predict(cv::Mat(), 0.1).empty());
  EXPECT_EQ(probe->calls, 0);
}

TEST(DetectorEngineFake, MalformedModelOutputThrows) {
  auto probe = std::make_shared<Probe>();
  DetectorEngine too_few(std::make_unique<FakeModel>(probe, [] { return std::vector<Tensor>{}; }),
                         640);
  const cv::Mat frame(100, 200, CV_8UC3);
  EXPECT_THROW(static_cast<void>(too_few.predict(frame, 0.5)), InferenceError);

  DetectorEngine bad_shape(
      std::make_unique<FakeModel>(probe,
                                  [] {
                                    return std::vector<Tensor>{
                                        make_tensor({1, 3, 5}, std::vector<float>(15)),
                                        make_tensor({1, 2, 3}, std::vector<float>(6))};
                                  }),
      640);
  EXPECT_THROW(static_cast<void>(bad_shape.predict(frame, 0.5)), InferenceError);
}

TEST(OcrEngineFake, DecodesFakeProbabilitiesWithDictionary) {
  const auto dict = std::filesystem::temp_directory_path() / "sentinel_test_dict.txt";
  {
    std::ofstream out(dict);
    out << "A\nB\nC\n";  // charset = blank, A, B, C, space
  }
  auto probe = std::make_shared<Probe>();
  // classes: blank A B C space; steps: A A blank B B -> "AB"
  const Tensor probs = make_tensor({1, 5, 5}, {0.0F, 0.9F, 0.0F, 0.1F, 0.0F,    // A
                                               0.1F, 0.8F, 0.0F, 0.1F, 0.0F,    // A (repeat)
                                               0.9F, 0.0F, 0.1F, 0.0F, 0.0F,    // blank
                                               0.0F, 0.1F, 0.7F, 0.2F, 0.0F,    // B
                                               0.0F, 0.0F, 0.6F, 0.4F, 0.0F});  // B (repeat)
  OcrEngine engine(std::make_unique<FakeModel>(probe, [&] { return std::vector<Tensor>{probs}; }),
                   dict.string());

  const OcrResult r = engine.recognize(cv::Mat(40, 120, CV_8UC3, cv::Scalar(255, 255, 255)));
  EXPECT_EQ(r.text, "AB");
  EXPECT_NEAR(r.conf, (0.9 + 0.7) / 2.0, 1e-6);
  ASSERT_EQ(probe->last_inputs.size(), 1U);
  EXPECT_EQ(probe->last_inputs[0].name, "x");
  EXPECT_EQ(probe->last_inputs[0].tensor.shape, (std::vector<std::size_t>{1, 3, 48, 320}));
  std::filesystem::remove(dict);
}

TEST(OcrEngineFake, MissingDictionaryThrows) {
  auto probe = std::make_shared<Probe>();
  EXPECT_THROW(OcrEngine(std::make_unique<FakeModel>(probe, [] { return std::vector<Tensor>{}; }),
                         "/nonexistent/dict.txt"),
               InferenceError);
}
