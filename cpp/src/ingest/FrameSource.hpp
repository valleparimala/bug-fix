#pragma once
// Phase 6: video input. Replaces the Go ingestion's `ffmpeg ... -f mjpeg pipe:1` subprocess +
// JPEG scanner with in-process libav: no per-camera process, no JPEG encode/decode, no base64.
//
// One source = one stream (RTSP URL or video file). Decoded frames are scaled to the AI size and
// delivered as BGR images at `target_fps` (all other frames are decoded - P-frames need them - but
// never converted).

#include <atomic>
#include <memory>
#include <opencv2/core.hpp>
#include <optional>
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

class IFrameSource {
 public:
  IFrameSource() = default;
  virtual ~IFrameSource() = default;
  IFrameSource(const IFrameSource&) = delete;
  IFrameSource& operator=(const IFrameSource&) = delete;
  IFrameSource(IFrameSource&&) = delete;
  IFrameSource& operator=(IFrameSource&&) = delete;

  // Blocks until the next frame. nullopt = clean end of stream (not looping) or interrupt().
  // Throws SourceError on I/O or decode failure; the caller reconnects.
  virtual std::optional<Frame> next() = 0;

  // Makes a blocked next() return promptly. Thread-safe; irreversible for this instance.
  virtual void interrupt() noexcept = 0;

  // True when frames are decoded on a hardware device (diagnostics).
  [[nodiscard]] virtual bool hardware_decoding() const noexcept = 0;
};

// Opens `url` with libav. Throws SourceError when it cannot be opened or has no video.
[[nodiscard]] std::unique_ptr<IFrameSource> open_ffmpeg_source(const std::string& url,
                                                               const SourceOptions& options);

}  // namespace sentinel::ingest
