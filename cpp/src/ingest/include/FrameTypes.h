#pragma once
// Video input values: the decoded frame, the source settings and its error type (see
// interfaces/IFrameSource.h and ingest/FfmpegSource.h).

#include <atomic>
#include <opencv2/core.hpp>
#include <stdexcept>
#include <string>

namespace sentinel::ingest {

class SourceError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct Frame {
  cv::Mat bgr;              // CV_8UC3, size = SourceOptions::width x height
  double pts_seconds{0.0};  // monotonic stream time (keeps increasing across file loops)
  // True: also due for the AI (target_fps). False: delivered only for the live preview.
  bool analyze{true};
};

struct SourceOptions {
  int width{1280};
  int height{720};
  double target_fps{5.0};  // 0 = deliver every decoded frame
  // Extra frames for the live view: when > 0 the source also delivers frames at this rate
  // (Frame::analyze is false for the ones the AI does not need). 0 = only the AI frames.
  double preview_fps{0.0};
  bool tcp{true};        // RTSP over TCP (avoids UDP loss, same as the Go ingestion)
  bool loop{false};      // restart at end of file (simulates a live camera, like `-stream_loop -1`)
  bool realtime{false};  // pace file playback to its timestamps (like `-re`)
  int decode_threads{2};
  int read_timeout_ms{10000};  // no data for this long -> SourceError (network sources)
  // "auto" = first working device of cuda, vaapi, qsv; or one FFmpeg device type name ("vaapi",
  // "qsv", "cuda", "drm", ...); empty = software decode. If the device cannot be created the source
  // logs a warning and falls back to software.
  std::string hwaccel;
  std::string hwaccel_device;  // e.g. /dev/dri/renderD128 (optional)
  // Optional external cancel flag (owned by the caller, must outlive the source). Unlike
  // IFrameSource::interrupt it also aborts a connection attempt that is still in progress.
  const std::atomic<bool>* cancel{nullptr};
};

}  // namespace sentinel::ingest
