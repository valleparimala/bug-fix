// RKNN backend against the runtime test double: binding, validation, error mapping, lifetimes.

#include <gtest/gtest.h>
#include <rknn_api.h>

#include <cstdio>
#include <fstream>

#include "BackendRegistry.h"
#include "fake_rknnrt.h"

using namespace sentinel::infer;
namespace fake = sentinel::fake_rknn;

namespace {

class RknnBackend : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::reset();
    path_ = ::testing::TempDir() + "fake.rknn";
    std::ofstream(path_, std::ios::binary) << "RKNN-fake-model-bytes";
    options_.backend = "rknn";
  }
  void TearDown() override {
    std::remove(path_.c_str());
    EXPECT_EQ(fake::state().live_contexts, 0) << "an rknn context leaked";
    EXPECT_EQ(fake::state().live_output_buffers, 0) << "an rknn output buffer leaked";
  }
  static Tensor tensor(std::vector<std::size_t> shape, float fill) {
    Tensor t;
    t.shape = std::move(shape);
    t.data.assign(t.element_count(), fill);
    return t;
  }

  std::string path_;
  BackendOptions options_;
};

}  // namespace

TEST_F(RknnBackend, ReportsStaticShapes) {
  fake::state().inputs = {{"x", {1, 3, 48, 320}}};
  fake::state().outputs = {{"out", {1, 80, 6625}}};
  const auto model = load_model(path_, options_);
  EXPECT_TRUE(model->has_static_input_shapes());
}

TEST_F(RknnBackend, BindsInputsByNameRegardlessOfCallOrderAndReturnsOutputsInOrder) {
  fake::state().inputs = {{"image", {1, 3, 4, 4}}, {"scale_factor", {1, 2}}};
  fake::state().outputs = {{"boxes", {2, 6}}, {"num", {1}}};
  const auto model = load_model(path_, options_);

  // Caller lists scale_factor first; the model's input 0 is "image" and must carry 7.0.
  const auto out =
      model->run({{"scale_factor", tensor({1, 2}, 1.0F)}, {"image", tensor({1, 3, 4, 4}, 7.0F)}});

  ASSERT_EQ(out.size(), 2U);
  EXPECT_EQ(out[0].shape, (std::vector<std::size_t>{2, 6}));
  EXPECT_FLOAT_EQ(out[0].data[0], 7.0F);  // fake fills output i with input0[0] + i
  EXPECT_FLOAT_EQ(out[1].data[0], 8.0F);
  EXPECT_EQ(fake::state().runs, 1);
  EXPECT_EQ(fake::state().last_input_type, static_cast<uint32_t>(RKNN_TENSOR_FLOAT32));
  EXPECT_EQ(fake::state().last_input_fmt, static_cast<uint32_t>(RKNN_TENSOR_NCHW));
  EXPECT_EQ(fake::state().last_want_float, 1);
}

TEST_F(RknnBackend, AnUnnamedSingleInputIsBoundPositionally) {
  fake::state().inputs = {{"", {1, 4}}};
  fake::state().outputs = {{"o", {1, 2}}};
  const auto model = load_model(path_, options_);
  const auto out = model->run({{"x", tensor({1, 4}, 3.0F)}});
  EXPECT_FLOAT_EQ(out.at(0).data.at(0), 3.0F);
}

TEST_F(RknnBackend, RejectsWrongSizedMissingUnknownAndDuplicateInputs) {
  fake::state().inputs = {{"x", {1, 4}}};
  fake::state().outputs = {{"o", {1, 2}}};
  const auto model = load_model(path_, options_);
  EXPECT_THROW((void)model->run({{"x", tensor({1, 5}, 0.0F)}}), InferenceError);  // wrong size
  EXPECT_THROW((void)model->run({}), InferenceError);                             // missing
  EXPECT_THROW((void)model->run({{"y", tensor({1, 4}, 0.0F)}}), InferenceError);  // unknown
  EXPECT_THROW((void)model->run({{"x", tensor({1, 4}, 0.0F)}, {"x", tensor({1, 4}, 0.0F)}}),
               InferenceError);  // duplicate
  EXPECT_EQ(fake::state().runs, 0) << "invalid calls must not reach the NPU";
}

TEST_F(RknnBackend, InitFailureIsReportedWithTheReason) {
  fake::state().inputs = {{"x", {1, 4}}};
  fake::state().init_rc = RKNN_ERR_TARGET_PLATFORM_UNMATCH;
  try {
    (void)load_model(path_, options_);
    FAIL() << "expected InferenceError";
  } catch (const InferenceError& e) {
    EXPECT_NE(std::string(e.what()).find("different platform"), std::string::npos) << e.what();
  }
}

TEST_F(RknnBackend, MissingOrEmptyFileFailsBeforeTouchingTheRuntime) {
  EXPECT_THROW((void)load_model(path_ + ".nope", options_), InferenceError);
  std::ofstream(path_, std::ios::binary | std::ios::trunc).close();
  EXPECT_THROW((void)load_model(path_, options_), InferenceError);
  EXPECT_EQ(fake::state().live_contexts, 0);
}

TEST_F(RknnBackend, RunFailureThrowsAndTheModelStaysUsable) {
  fake::state().inputs = {{"x", {1, 4}}};
  fake::state().outputs = {{"o", {1, 2}}};
  const auto model = load_model(path_, options_);
  fake::state().run_rc = RKNN_ERR_DEVICE_UNAVAILABLE;
  EXPECT_THROW((void)model->run({{"x", tensor({1, 4}, 0.0F)}}), InferenceError);
  fake::state().run_rc = 0;
  fake::state().outputs_get_rc = RKNN_ERR_FAIL;
  EXPECT_THROW((void)model->run({{"x", tensor({1, 4}, 0.0F)}}), InferenceError);
  fake::state().outputs_get_rc = 0;
  EXPECT_NO_THROW((void)model->run({{"x", tensor({1, 4}, 0.0F)}}));
}

TEST_F(RknnBackend, AutoSelectsRknnForRknnFilesAndEveryInstanceReleasesItsContext) {
  fake::state().inputs = {{"x", {1, 4}}};
  fake::state().outputs = {{"o", {1, 2}}};
  const BackendOptions automatic;  // backend = "auto" -> chosen by the .rknn extension
  {
    const auto a = load_model(path_, automatic);
    const auto b = load_model(path_, automatic);
    EXPECT_EQ(fake::state().live_contexts, 2);
  }
  EXPECT_EQ(fake::state().live_contexts, 0);
}
