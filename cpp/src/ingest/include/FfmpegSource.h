#pragma once
// libav (FFmpeg) implementation of IFrameSource. Replaces the Go ingestion's `ffmpeg ... -f mjpeg
// pipe:1` subprocess + JPEG scanner with in-process decoding: no per-camera process, no JPEG
// encode/decode, no base64.
//
// One source = one stream (RTSP URL or video file). Decoded frames are scaled to the AI size and
// delivered as BGR images at `target_fps` (all other frames are decoded - P-frames need them - but
// never converted). The libav state lives in Impl (pimpl), so no other file includes libav.

#include <memory>
#include <optional>
#include <string>

#include "FrameTypes.h"
#include "IFrameSource.h"

namespace sentinel::ingest {

class FfmpegSource final : public IFrameSource {
 public:
  // Opens `url`. Throws SourceError when it cannot be opened or has no video.
  FfmpegSource(const std::string& url, const SourceOptions& options);
  ~FfmpegSource() override;

  FfmpegSource(const FfmpegSource&) = delete;
  FfmpegSource& operator=(const FfmpegSource&) = delete;
  FfmpegSource(FfmpegSource&&) = delete;
  FfmpegSource& operator=(FfmpegSource&&) = delete;

  std::optional<Frame> next() override;
  void interrupt() noexcept override;
  [[nodiscard]] bool hardware_decoding() const noexcept override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

// Factory used by the edge service: opens `url` with libav.
[[nodiscard]] std::unique_ptr<IFrameSource> open_ffmpeg_source(const std::string& url,
                                                               const SourceOptions& options);

}  // namespace sentinel::ingest
