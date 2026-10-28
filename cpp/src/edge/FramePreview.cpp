#include "edge/FramePreview.hpp"

#include <chrono>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <thread>
#include <utility>
#include <vector>

#include "core/Base64.hpp"
#include "core/BoundedQueue.hpp"
#include "core/Log.hpp"
#include "worker/AmqpTransport.hpp"

namespace sentinel::edge {
namespace {

constexpr std::chrono::milliseconds kPollSlice{200};  // how often the worker checks for shutdown

struct PreviewFrame {
  std::string camera_id;
  cv::Mat bgr;
  double timestamp{0.0};
  long long seq{0};
};

class FramePreview final : public IFramePreview {
 public:
  FramePreview(std::function<std::unique_ptr<worker::IMessagePublisher>()> connect,
               const PreviewOptions& options, std::function<double()> now)
      : connect_(std::move(connect)),
        options_(options),
        interval_(1.0 / options.fps),
        now_(std::move(now)),
        queue_(options.queue_capacity) {
    thread_ = std::thread([this] { run(); });
  }

  ~FramePreview() override {
    queue_.close();  // the worker drains what is left, then exits
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  FramePreview(const FramePreview&) = delete;
  FramePreview& operator=(const FramePreview&) = delete;
  FramePreview(FramePreview&&) = delete;
  FramePreview& operator=(FramePreview&&) = delete;

  void offer(const std::string& camera_id, const cv::Mat& bgr) override {
    if (bgr.empty()) {
      return;
    }
    const double now = now_();
    long long seq = 0;
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      CameraState& state = cameras_[camera_id];
      if (options_.throttle && now < state.next_due) {
        return;  // not due: the common case, costs one map lookup
      }
      state.next_due = now + interval_;
      seq = state.seq++;
    }
    queue_.push({camera_id, bgr.clone(), now, seq});  // the camera keeps writing into its buffer
  }

 private:
  struct CameraState {
    double next_due{0.0};
    long long seq{0};
  };

  void run() {
    while (true) {
      std::optional<PreviewFrame> item = queue_.pop(kPollSlice);
      if (!item) {
        if (queue_.finished()) {
          return;
        }
        continue;
      }
      try {
        send(*item);
      } catch (const std::exception& e) {
        core::log_warn(std::string("preview frame not sent: ") + e.what(),
                       {{"camera", item->camera_id}});
      }
    }
  }

  void send(const PreviewFrame& frame) {
    std::vector<unsigned char> jpeg;
    cv::imencode(".jpg", frame.bgr, jpeg, {cv::IMWRITE_JPEG_QUALITY, options_.jpeg_quality});

    nlohmann::ordered_json j;
    j["camera_id"] = frame.camera_id;
    j["timestamp"] = frame.timestamp;
    j["frame_data"] = core::base64_encode(jpeg);
    j["width"] = frame.bgr.cols;
    j["height"] = frame.bgr.rows;
    j["frame_seq"] = frame.seq;
    const std::string body = j.dump();
    const std::string key = "frames.full." + frame.camera_id;

    // One reconnect per frame: a broker restart costs at most a few pictures, never a stall.
    for (int attempt = 0; attempt < 2; ++attempt) {
      try {
        if (!publisher_) {
          publisher_ = connect_();
        }
        publisher_->publish(key, body);
        return;
      } catch (const worker::TransportError& e) {
        publisher_.reset();
        if (attempt == 1) {
          throw;
        }
        core::log_warn(std::string("preview: broker connection lost, reconnecting: ") + e.what());
      }
    }
  }

  std::function<std::unique_ptr<worker::IMessagePublisher>()> connect_;
  PreviewOptions options_;
  double interval_;
  std::function<double()> now_;
  core::BoundedQueue<PreviewFrame> queue_;
  std::mutex mutex_;
  std::map<std::string, CameraState> cameras_;            // guarded by mutex_
  std::unique_ptr<worker::IMessagePublisher> publisher_;  // worker thread only
  std::thread thread_;  // declared last: started in the constructor body, joined first
};

}  // namespace

std::unique_ptr<IFramePreview> make_preview(
    std::function<std::unique_ptr<worker::IMessagePublisher>()> connect,
    const PreviewOptions& options, std::function<double()> now) {
  if (options.fps <= 0.0) {
    return nullptr;
  }
  return std::make_unique<FramePreview>(std::move(connect), options, std::move(now));
}

std::unique_ptr<IFramePreview> make_amqp_preview(const std::string& url,
                                                 const std::string& exchange,
                                                 const PreviewOptions& options) {
  worker::AmqpConfig config;
  config.url = url;
  config.exchange = exchange;
  config.consume = false;  // publish-only connection
  return make_preview(
      [config] { return std::unique_ptr<worker::IMessagePublisher>(worker::connect_amqp(config)); },
      options,
      [] {
        return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch())
            .count();
      });
}

}  // namespace sentinel::edge
