#include <gtest/gtest.h>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "MotionGate.h"

using sentinel::ingest::MotionGate;
using sentinel::ingest::MotionGateParams;

namespace {

// A textured background (so that "static" is not a trivially uniform image).
cv::Mat scene(int brightness = 0) {
  cv::Mat img(180, 320, CV_8UC3);
  for (int y = 0; y < img.rows; ++y) {
    for (int x = 0; x < img.cols; ++x) {
      const int v = 80 + ((x / 20 + y / 20) % 2) * 40 + brightness;
      img.at<cv::Vec3b>(y, x) =
          cv::Vec3b(static_cast<unsigned char>(v), static_cast<unsigned char>(v + 5),
                    static_cast<unsigned char>(v - 5));
    }
  }
  return img;
}

cv::Mat with_object(int x) {
  cv::Mat img = scene();
  cv::rectangle(img, cv::Rect(x, 60, 50, 40), cv::Scalar(240, 240, 240),
                cv::FILLED);  // bright vehicle
  return img;
}

constexpr double kDt = 0.2;  // 5 fps

}  // namespace

TEST(MotionGate, StaticSceneIsGatedAfterWarmup) {
  MotionGate gate;
  const cv::Mat frame = scene();
  EXPECT_TRUE(gate.update(frame, 0.0).pass) << "first frame initialises the background";
  EXPECT_TRUE(gate.update(frame, kDt).pass) << "second warm-up frame";
  for (int i = 2; i < 30; ++i) {
    const auto d = gate.update(frame, i * kDt);
    EXPECT_FALSE(d.pass) << "frame " << i;
    EXPECT_FALSE(d.motion);
    EXPECT_LT(d.changed, 1e-9);
  }
}

TEST(MotionGate, SensorNoiseDoesNotCountAsMotion) {
  MotionGate gate;
  cv::RNG rng(1234);
  int passed_after_warmup = 0;
  for (int i = 0; i < 50; ++i) {
    cv::Mat noisy = scene();
    cv::Mat noise(noisy.size(), CV_8SC3);
    rng.fill(noise, cv::RNG::NORMAL, 0,
             14);  // heavy sensor noise: sigma 14 grey levels per channel
    cv::add(noisy, noise, noisy, cv::noArray(), CV_8UC3);
    const auto d = gate.update(noisy, i * kDt);
    if (i >= 3 && d.pass) ++passed_after_warmup;
  }
  EXPECT_EQ(passed_after_warmup, 0);
}

TEST(MotionGate, MovingObjectPassesAndHoldKeepsTheSequenceContinuous) {
  MotionGate gate;  // hold_seconds = 2
  double t = 0.0;
  for (int i = 0; i < 6; ++i, t += kDt)
    (void)gate.update(scene(), t);  // settle on the static scene
  EXPECT_FALSE(gate.update(scene(), t).pass);

  int moving_passed = 0;
  for (int i = 0; i < 5; ++i) {  // an object crossing the frame
    t += kDt;
    const auto d = gate.update(with_object(20 + i * 50), t);
    if (d.pass && d.motion) ++moving_passed;
  }
  EXPECT_EQ(moving_passed, 5);

  // Object is gone: frames keep flowing for hold_seconds (2 s = 10 frames), then stop.
  int held = 0;
  int gated = 0;
  for (int i = 0; i < 20; ++i) {
    t += kDt;
    const auto d = gate.update(scene(), t);
    (d.pass ? held : gated) += 1;
  }
  EXPECT_GE(held, 8);
  EXPECT_LE(held, 12);
  EXPECT_GE(gated, 8);
}

TEST(MotionGate, GlobalBrightnessChangeCountsAsMotion) {
  MotionGate gate;
  double t = 0.0;
  for (int i = 0; i < 6; ++i, t += kDt) (void)gate.update(scene(), t);
  const auto d = gate.update(scene(/*brightness=*/60), t);  // e.g. lights switched on
  EXPECT_TRUE(d.motion);
  EXPECT_GT(d.changed, 0.9);
}

TEST(MotionGate, ResetRestartsTheWarmup) {
  MotionGate gate;
  double t = 0.0;
  for (int i = 0; i < 8; ++i, t += kDt) (void)gate.update(scene(), t);
  EXPECT_FALSE(gate.update(scene(), t).pass);
  gate.reset();
  EXPECT_TRUE(gate.update(scene(), t + kDt).pass);
  EXPECT_TRUE(gate.update(scene(), t + 2 * kDt).pass);
  EXPECT_FALSE(gate.update(scene(), t + 3 * kDt).pass);
}

TEST(MotionGate, RejectsBadInputAndParameters) {
  MotionGate gate;
  EXPECT_THROW(static_cast<void>(gate.update(cv::Mat(), 0.0)), std::invalid_argument);
  EXPECT_THROW(static_cast<void>(gate.update(cv::Mat(10, 10, CV_8UC1), 0.0)),
               std::invalid_argument);
  MotionGateParams bad;
  bad.analysis_width = 2;
  EXPECT_THROW(MotionGate{bad}, std::invalid_argument);
  bad = {};
  bad.background_rate = 0.0;
  EXPECT_THROW(MotionGate{bad}, std::invalid_argument);
}

TEST(MotionGate, WorksOnDifferentFrameSizesAndRecoversFromAResize) {
  MotionGate gate;
  (void)gate.update(cv::Mat(360, 640, CV_8UC3, cv::Scalar(90, 90, 90)), 0.0);
  EXPECT_TRUE(gate.update(cv::Mat(720, 1280, CV_8UC3, cv::Scalar(90, 90, 90)), 0.2).pass)
      << "same width after shrinking but different aspect re-initialises the background";
}

TEST(MotionGate, BackgroundAdaptsToAPermanentChange) {
  // A vehicle parks in view and stays: first it counts as motion, then it becomes background and
  // the gate closes again (a frozen background would keep the gate open forever).
  MotionGate gate;
  double t = 0.0;
  for (int i = 0; i < 6; ++i, t += kDt) (void)gate.update(scene(), t);
  const cv::Mat parked = with_object(100);

  EXPECT_TRUE(gate.update(parked, t).motion) << "the arrival is motion";
  bool gated_again = false;
  for (int i = 0; i < 80 && !gated_again; ++i) {
    t += kDt;
    gated_again = !gate.update(parked, t).pass;
  }
  EXPECT_TRUE(gated_again) << "after the scene settles the gate closes again";
}
