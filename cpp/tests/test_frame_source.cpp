// FFmpeg frame source on a small video the test writes itself (MJPEG AVI via OpenCV).

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include <thread>

#include "FfmpegSource.h"

using namespace sentinel::ingest;
using namespace std::chrono_literals;

namespace {

// 2 s of 25 fps video, 320x180, with a square that moves right.
std::string make_video(const std::string& name) {
  const auto path = (std::filesystem::temp_directory_path() / name).string();
  cv::VideoWriter writer(path, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'), 25.0,
                         cv::Size(320, 180));
  EXPECT_TRUE(writer.isOpened()) << "OpenCV cannot write MJPEG here";
  for (int i = 0; i < 50; ++i) {
    cv::Mat img(180, 320, CV_8UC3, cv::Scalar(60, 70, 80));
    cv::rectangle(img, cv::Rect(5 + i * 5, 60, 40, 40), cv::Scalar(220, 220, 220), cv::FILLED);
    writer.write(img);
  }
  return path;
}

SourceOptions base_options() {
  SourceOptions o;
  o.width = 640;
  o.height = 360;
  o.target_fps = 5.0;
  return o;
}

}  // namespace

TEST(FrameSource, DeliversFramesAtTheTargetRateScaledToTheRequestedSize) {
  const std::string path = make_video("sentinel_src_a.avi");
  auto source = open_ffmpeg_source(path, base_options());
  std::vector<double> pts;
  while (auto f = source->next()) {
    EXPECT_EQ(f->bgr.size(), cv::Size(640, 360));
    EXPECT_EQ(f->bgr.type(), CV_8UC3);
    pts.push_back(f->pts_seconds);
  }
  ASSERT_GE(pts.size(), 9U);
  ASSERT_LE(pts.size(), 11U) << "50 frames at 25 fps thinned to 5 fps = about 10 frames";
  for (std::size_t i = 1; i < pts.size(); ++i) {
    EXPECT_NEAR(pts[i] - pts[i - 1], 0.2, 0.05) << "frame " << i;
  }
}

TEST(FrameSource, ZeroTargetFpsDeliversEveryDecodedFrame) {
  const std::string path = make_video("sentinel_src_b.avi");
  SourceOptions o = base_options();
  o.target_fps = 0.0;
  auto source = open_ffmpeg_source(path, o);
  int n = 0;
  while (source->next()) ++n;
  EXPECT_EQ(n, 50);
}

TEST(FrameSource, FrameContentSurvivesDecodingAndScaling) {
  const std::string path = make_video("sentinel_src_c.avi");
  SourceOptions o = base_options();
  o.target_fps = 0.0;
  auto source = open_ffmpeg_source(path, o);
  const auto first = source->next();
  ASSERT_TRUE(first.has_value());
  // First frame: square at x = 5..45 of 320 -> 10..90 of 640; background is (60,70,80) BGR.
  const cv::Vec3b background = first->bgr.at<cv::Vec3b>(300, 600);
  const cv::Vec3b square = first->bgr.at<cv::Vec3b>(160, 50);
  EXPECT_NEAR(background[0], 60, 12);
  EXPECT_NEAR(background[2], 80, 12);
  EXPECT_GT(square[0], 190) << "the bright square is where it should be";
}

TEST(FrameSource, LoopingKeepsStreamTimeIncreasingAcrossTheRestart) {
  const std::string path = make_video("sentinel_src_d.avi");
  SourceOptions o = base_options();
  o.loop = true;
  auto source = open_ffmpeg_source(path, o);
  double last = -1.0;
  for (int i = 0; i < 35; ++i) {  // one pass is ~10 frames at 5 fps: this spans three loops
    const auto f = source->next();
    ASSERT_TRUE(f.has_value()) << "frame " << i;
    EXPECT_GT(f->pts_seconds, last) << "stream time must never run backwards (frame " << i << ")";
    last = f->pts_seconds;
  }
  EXPECT_GT(last, 5.0);
}

TEST(FrameSource, RealtimePacingFollowsTheStreamClock) {
  const std::string path = make_video("sentinel_src_e.avi");
  SourceOptions o = base_options();
  o.target_fps = 10.0;
  o.realtime = true;
  auto source = open_ffmpeg_source(path, o);
  const auto begin = std::chrono::steady_clock::now();
  for (int i = 0; i < 10; ++i) ASSERT_TRUE(source->next().has_value());
  const auto elapsed = std::chrono::steady_clock::now() - begin;
  EXPECT_GE(elapsed, 800ms) << "10 frames at 10 fps take about a second, not a few milliseconds";
  EXPECT_LE(elapsed, 3s);
}

TEST(FrameSource, InterruptWakesABlockedReader) {
  const std::string path = make_video("sentinel_src_f.avi");
  SourceOptions o = base_options();
  o.loop = true;
  o.realtime = true;
  o.target_fps = 1.0;  // one frame per second: next() mostly sleeps
  auto source = open_ffmpeg_source(path, o);
  ASSERT_TRUE(source->next().has_value());
  std::thread interrupter([&] {
    std::this_thread::sleep_for(100ms);
    source->interrupt();
  });
  const auto begin = std::chrono::steady_clock::now();
  const auto f = source->next();
  interrupter.join();
  EXPECT_FALSE(f.has_value());
  EXPECT_LT(std::chrono::steady_clock::now() - begin, 900ms);
}

TEST(FrameSource, ExternalCancelFlagStopsTheSource) {
  const std::string path = make_video("sentinel_src_g.avi");
  std::atomic<bool> cancel{false};
  SourceOptions o = base_options();
  o.cancel = &cancel;
  auto source = open_ffmpeg_source(path, o);
  ASSERT_TRUE(source->next().has_value());
  cancel = true;
  EXPECT_FALSE(source->next().has_value());
}

TEST(FrameSource, MissingFileAndNonVideoFilesAreReported) {
  EXPECT_THROW(static_cast<void>(open_ffmpeg_source("/nonexistent/video.mp4", base_options())),
               SourceError);

  const auto text = (std::filesystem::temp_directory_path() / "sentinel_not_video.txt").string();
  std::ofstream(text) << "this is not a video\n";
  EXPECT_THROW(static_cast<void>(open_ffmpeg_source(text, base_options())), SourceError);
}

TEST(FrameSource, HardwareDecodingIsOptionalAndFallsBackToSoftware) {
  const std::string path = make_video("sentinel_src_h.avi");
  SourceOptions o = base_options();
  o.hwaccel = "not-a-real-accelerator";
  EXPECT_THROW(static_cast<void>(open_ffmpeg_source(path, o)), SourceError)
      << "a typo in the setting is an error";

  o.hwaccel = "vaapi";  // a valid FFmpeg device type, but there is no GPU in this environment
  auto source = open_ffmpeg_source(path, o);
  EXPECT_FALSE(source->hardware_decoding()) << "no device -> software decoding with a warning";
  EXPECT_TRUE(source->next().has_value()) << "and decoding still works";
}

TEST(FrameSource, AutoHardwareDetectionNeverFailsAndFallsBackToSoftware) {
  const std::string path = make_video("sentinel_src_auto.avi");
  SourceOptions o = base_options();
  o.hwaccel = "auto";  // no GPU in the test container: every candidate is skipped
  auto source = open_ffmpeg_source(path, o);
  EXPECT_FALSE(source->hardware_decoding());
  EXPECT_TRUE(source->next().has_value()) << "software decoding still delivers frames";
}

// Opt-in check on a machine with a GPU: SENTINEL_TEST_VIDEO=<h264 file>
// SENTINEL_TEST_HWACCEL=<name>.
TEST(FrameSource, HardwareDecodeOnThisMachineWhenRequested) {
  const char* video = std::getenv("SENTINEL_TEST_VIDEO");    // NOLINT(concurrency-mt-unsafe)
  const char* accel = std::getenv("SENTINEL_TEST_HWACCEL");  // NOLINT(concurrency-mt-unsafe)
  if (video == nullptr || accel == nullptr) {
    GTEST_SKIP() << "set SENTINEL_TEST_VIDEO and SENTINEL_TEST_HWACCEL to run";
  }
  SourceOptions o = base_options();
  o.hwaccel = accel;
  auto source = open_ffmpeg_source(video, o);
  EXPECT_TRUE(source->hardware_decoding()) << accel << " was requested but is not in use";
  int frames = 0;
  while (source->next().has_value()) {
    ++frames;
  }
  EXPECT_GE(frames, 5);
}

TEST(FrameSource, OffFalseAndNoneMeanSoftwareDecoding) {
  const std::string path = make_video("sentinel_src_off.avi");
  for (const char* value : {"off", "false", "none"}) {
    SourceOptions o = base_options();
    o.hwaccel = value;
    auto source = open_ffmpeg_source(path, o);
    EXPECT_FALSE(source->hardware_decoding()) << value;
    EXPECT_TRUE(source->next().has_value()) << value;
  }
}

TEST(FrameSource, PreviewFramesAreDeliveredAtTheirOwnRateAndFlaggedForTheAi) {
  const std::string path = make_video("sentinel_src_prev.avi");
  SourceOptions o = base_options();  // the AI gets 5 fps
  o.preview_fps = 25.0;              // the live view gets every frame of this 25 fps video
  auto source = open_ffmpeg_source(path, o);
  int total = 0;
  int analysis = 0;
  while (auto f = source->next()) {
    ++total;
    analysis += f->analyze ? 1 : 0;
  }
  EXPECT_GE(total, 48) << "a preview frame for (almost) every decoded frame";
  EXPECT_GE(analysis, 9);
  EXPECT_LE(analysis, 11) << "the AI still gets about 5 fps";
}

TEST(FrameSource, WithoutPreviewEveryDeliveredFrameIsForTheAi) {
  const std::string path = make_video("sentinel_src_noprev.avi");
  auto source = open_ffmpeg_source(path, base_options());
  while (auto f = source->next()) {
    EXPECT_TRUE(f->analyze);
  }
}

// The AI frame is smaller than the camera's picture: plates are read from `detail`.
TEST(FrameSource, AiFramesCarryTheCameraPictureInDetailWhenItIsLargerThanTheAiFrame) {
  const std::string path = make_video("sentinel_src_detail.avi");  // 320x180 camera
  SourceOptions o = base_options();
  o.width = 160;
  o.height = 90;
  o.target_fps = 0.0;
  o.detail_max_width = 2560;
  auto source = open_ffmpeg_source(path, o);
  const auto first = source->next();
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->bgr.size(), cv::Size(160, 90));
  ASSERT_FALSE(first->detail.empty());
  EXPECT_EQ(first->detail.size(), cv::Size(320, 180)) << "never upscaled past the camera";
  EXPECT_EQ(first->detail.type(), CV_8UC3);
  // The square of the first frame: x = 5..45, y = 60..100 of the 320x180 picture.
  EXPECT_GT(first->detail.at<cv::Vec3b>(80, 25)[0], 180);
  EXPECT_LT(first->detail.at<cv::Vec3b>(150, 300)[0], 100);
}

TEST(FrameSource, DetailIsShrunkToItsMaxWidthKeepingTheAspect) {
  const std::string path = make_video("sentinel_src_detail2.avi");
  SourceOptions o = base_options();
  o.width = 160;
  o.height = 90;
  o.detail_max_width = 240;
  auto source = open_ffmpeg_source(path, o);
  const auto first = source->next();
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->detail.size(), cv::Size(240, 134)) << "180 * 240 / 320 = 135, made even";
}

TEST(FrameSource, NoDetailWhenOffOrWhenItWouldNotBeLargerThanTheAiFrame) {
  const std::string path = make_video("sentinel_src_detail3.avi");
  SourceOptions off = base_options();  // AI frame 640x360 is already larger than the 320x180 camera
  off.detail_max_width = 2560;
  EXPECT_TRUE(open_ffmpeg_source(path, off)->next()->detail.empty());

  SourceOptions disabled = base_options();
  disabled.width = 160;
  disabled.height = 90;
  disabled.detail_max_width = 0;
  EXPECT_TRUE(open_ffmpeg_source(path, disabled)->next()->detail.empty());
}

TEST(FrameSource, LiveViewOnlyFramesCarryNoDetail) {
  const std::string path = make_video("sentinel_src_detail4.avi");
  SourceOptions o = base_options();
  o.width = 160;
  o.height = 90;
  o.preview_fps = 25.0;
  o.detail_max_width = 2560;
  auto source = open_ffmpeg_source(path, o);
  int preview_only = 0;
  while (auto f = source->next()) {
    EXPECT_EQ(f->detail.empty(), !f->analyze);
    preview_only += f->analyze ? 0 : 1;
  }
  EXPECT_GT(preview_only, 0);
}
