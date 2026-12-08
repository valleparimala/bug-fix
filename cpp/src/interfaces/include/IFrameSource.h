#pragma once
// One video input (RTSP stream or file) delivering decoded frames. Implemented by
// ingest/FfmpegSource; the edge service gets sources from a factory, so tests use fakes.

#include <optional>

#include "FrameTypes.h"

namespace sentinel::ingest {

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

}  // namespace sentinel::ingest
