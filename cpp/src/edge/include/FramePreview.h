#pragma once
// The dashboard's live view. The edge service already holds every camera's decoded frames, so it
// also publishes a JPEG stream (EDGE_PREVIEW_FPS per camera) to `frames.full.<camera>`, the routing
// key the API streams to the browser. This replaces the Go ingestion service, which pulled and
// decoded the same camera a second time just to produce these pictures.
//
// Design: the camera thread only calls offer() (throttle check, at most one shrunken copy); a
// bounded drop-oldest queue and one worker thread do the JPEG encoding and the broker round trip,
// so a slow broker can never stall a camera or grow memory.

#include <atomic>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>
#include <string>
#include <thread>

#include "BoundedQueue.h"
#include "IFramePreview.h"
#include "IMessagePublisher.h"

namespace sentinel::edge {

struct PreviewOptions {
  double fps{2.0};       // images per second per camera
  int jpeg_quality{80};  // dashboard-sized pictures, not evidence frames
  int width{1280};       // pictures wider than this are shrunk to it (0 = keep the size)
  std::size_t queue_capacity{8};
  // A camera nobody watches (no viewer queue bound to its routing key: the broker returns the
  // picture) is paused: no copy, no JPEG, no publish, only one test picture this often, which
  // resumes the full rate as soon as a viewer is there. Keep it under the API's 5 s stream timeout.
  // 0 = never pause.
  double idle_probe_seconds{2.0};
};

class FramePreview final : public IFramePreview {
 public:
  using PublisherFactory = std::function<std::unique_ptr<worker::IMessagePublisher>()>;
  using Clock = std::function<double()>;  // unix seconds

  // `connect` is called lazily and again after a TransportError. Starts the worker thread.
  FramePreview(PublisherFactory connect, const PreviewOptions& options, Clock now);
  ~FramePreview() override;  // drains the queue, then joins the worker

  FramePreview(const FramePreview&) = delete;
  FramePreview& operator=(const FramePreview&) = delete;
  FramePreview(FramePreview&&) = delete;
  FramePreview& operator=(FramePreview&&) = delete;

  void offer(const std::string& camera_id, const cv::Mat& bgr) override;

 private:
  struct PreviewFrame {
    std::string camera_id;
    cv::Mat bgr;
    double timestamp{0.0};
    long long seq{0};
  };
  struct CameraState {
    double next_due{0.0};
    long long seq{0};
    bool watched{true};      // the last picture reached a viewer
    double next_probe{0.0};  // while not watched: when the next test picture is due
  };

  void run();
  void note_sent(double offered_at);
  [[nodiscard]] bool send(const PreviewFrame& frame);  // false: no viewer took it
  void note_watched(const std::string& camera_id, bool watched);

  PublisherFactory connect_;
  PreviewOptions options_;
  double interval_;
  Clock now_;
  core::BoundedQueue<PreviewFrame> queue_;
  std::mutex mutex_;
  std::map<std::string, CameraState> cameras_;            // guarded by mutex_
  std::unique_ptr<worker::IMessagePublisher> publisher_;  // worker thread only
  // Live-view statistics, worker thread only.
  double report_start_{-1.0};
  long long sent_{0};
  double age_sum_ms_{0.0};
  double age_max_ms_{0.0};
  std::atomic<bool> stopping_{false};  // set by the destructor: drop pending pictures, no retries
  std::thread thread_;  // declared last: started in the constructor body, joined first
};

// Builds a preview on any publisher (tests use a fake). Returns nullptr when options.fps <= 0
// (preview disabled).
[[nodiscard]] std::unique_ptr<IFramePreview> make_preview(FramePreview::PublisherFactory connect,
                                                          const PreviewOptions& options,
                                                          FramePreview::Clock now);

// RabbitMQ implementation: JSON {camera_id, timestamp, frame_data (base64 JPEG), width, height,
// frame_seq} on `frames.full.<camera_id>` (the Go ingestion's message format, so the API is
// unchanged). Returns nullptr when options.fps <= 0 (preview disabled).
[[nodiscard]] std::unique_ptr<IFramePreview> make_amqp_preview(const std::string& url,
                                                               const std::string& exchange,
                                                               const PreviewOptions& options);

}  // namespace sentinel::edge
