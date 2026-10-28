#pragma once
// The dashboard's live view. The edge service already holds every camera's decoded frames, so it
// also publishes a thin JPEG stream (a few frames per second per camera) to `frames.full.<camera>`,
// the routing key the API streams to the browser. This replaces the Go ingestion service, which
// pulled and decoded the same camera a second time just to produce these pictures.
//
// Design: the camera thread only calls offer() (throttle check, at most one image copy); a
// bounded drop-oldest queue and one worker thread do the JPEG encoding and the broker round trip,
// so a slow broker can never stall a camera or grow memory.

#include <functional>
#include <memory>
#include <opencv2/core.hpp>
#include <string>

#include "worker/Transport.hpp"

namespace sentinel::edge {

class IFramePreview {
 public:
  IFramePreview() = default;
  virtual ~IFramePreview() = default;
  IFramePreview(const IFramePreview&) = delete;
  IFramePreview& operator=(const IFramePreview&) = delete;
  IFramePreview(IFramePreview&&) = delete;
  IFramePreview& operator=(IFramePreview&&) = delete;

  // Non-blocking and thread-safe; may be called for every decoded frame (it throttles itself).
  virtual void offer(const std::string& camera_id, const cv::Mat& bgr) = 0;
};

struct PreviewOptions {
  double fps{2.0};  // images per second per camera (0 = preview off)
  // true: offer() keeps at most `fps` pictures per camera. false: the caller already paces the
  // pictures (the frame source cuts them at the preview rate), so every offer is sent unless the
  // bounded queue is full.
  bool throttle{true};
  int jpeg_quality{70};  // dashboard-sized pictures, not evidence frames
  std::size_t queue_capacity{8};
};

// Builds a preview on any publisher (tests use a fake). `connect` is called lazily and again after
// a TransportError; `now` returns unix seconds (throttle and message timestamp).
[[nodiscard]] std::unique_ptr<IFramePreview> make_preview(
    std::function<std::unique_ptr<worker::IMessagePublisher>()> connect,
    const PreviewOptions& options, std::function<double()> now);

// RabbitMQ implementation: JSON {camera_id, timestamp, frame_data (base64 JPEG), width, height,
// frame_seq} on `frames.full.<camera_id>` (the Go ingestion's message format, so the API is
// unchanged). Returns nullptr when options.fps <= 0 (preview disabled).
[[nodiscard]] std::unique_ptr<IFramePreview> make_amqp_preview(const std::string& url,
                                                               const std::string& exchange,
                                                               const PreviewOptions& options);

}  // namespace sentinel::edge
