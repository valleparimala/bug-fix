#include "FfmpegSource.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "Log.h"

namespace sentinel::ingest {

constexpr core::Logger kLog{"FfmpegSource"};
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::int64_t kNoTimestamp = std::numeric_limits<std::int64_t>::min();  // AV_NOPTS_VALUE
constexpr std::string_view kAutoHwaccel = "auto";
// Tried in this order by hwaccel "auto": Nvidia NVDEC, then Intel/AMD VA-API, then Intel Quick
// Sync.
constexpr std::array<std::string_view, 3> kAutoCandidates = {"cuda", "vaapi", "qsv"};

std::string av_error(int code) {
  std::array<char, AV_ERROR_MAX_STRING_SIZE> buf{};
  av_strerror(code, buf.data(), buf.size());
  return {buf.data()};
}

// RAII wrappers: every libav object has exactly one owner.
struct FormatDeleter {
  void operator()(AVFormatContext* c) const noexcept { avformat_close_input(&c); }
};
struct CodecDeleter {
  void operator()(AVCodecContext* c) const noexcept { avcodec_free_context(&c); }
};
struct FrameDeleter {
  void operator()(AVFrame* f) const noexcept { av_frame_free(&f); }
};
struct PacketDeleter {
  void operator()(AVPacket* p) const noexcept { av_packet_free(&p); }
};
struct SwsDeleter {
  void operator()(SwsContext* s) const noexcept { sws_freeContext(s); }
};
struct BufferDeleter {
  void operator()(AVBufferRef* b) const noexcept { av_buffer_unref(&b); }
};

using FormatPtr = std::unique_ptr<AVFormatContext, FormatDeleter>;
using CodecPtr = std::unique_ptr<AVCodecContext, CodecDeleter>;
using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;
using SwsPtr = std::unique_ptr<SwsContext, SwsDeleter>;
using BufferPtr = std::unique_ptr<AVBufferRef, BufferDeleter>;

// Owns the options dictionary passed to avformat_open_input (which may replace the pointer).
struct Dict {
  AVDictionary* d{nullptr};
  Dict() = default;
  Dict(const Dict&) = delete;
  Dict& operator=(const Dict&) = delete;
  Dict(Dict&&) = delete;
  Dict& operator=(Dict&&) = delete;
  ~Dict() { av_dict_free(&d); }
};

// Chooses the hardware pixel format when the decoder offers it (FFmpeg's hw_decode pattern).
AVPixelFormat pick_hw_format(AVCodecContext* ctx, const AVPixelFormat* formats) {
  const AVPixelFormat wanted = *static_cast<const AVPixelFormat*>(ctx->opaque);
  // libav passes the offered formats as a NONE-terminated C array.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
  for (const AVPixelFormat* p = formats; *p != AV_PIX_FMT_NONE; ++p) {
    if (*p == wanted) {
      return *p;
    }
  }
  return AV_PIX_FMT_NONE;  // decoder cannot do it: the read loop reports the failure
}

}  // namespace

class FfmpegSource::Impl {
 public:
  Impl(const std::string& url, SourceOptions options) : options_(std::move(options)) { open(url); }

  std::optional<Frame> next() {
    while (!cancelled()) {
      // 1) Anything already decoded?
      if (auto frame = receive()) {
        return frame;
      }
      if (end_of_stream_) {
        return std::nullopt;
      }

      // 2) Feed the decoder with the next packet.
      deadline_.store(deadline_from_now());
      const int rc = av_read_frame(format_.get(), packet_.get());
      if (rc == AVERROR_EOF) {
        if (options_.loop) {
          rewind();
        } else {
          avcodec_send_packet(codec_.get(), nullptr);  // flush the decoder
          end_of_stream_ = true;
        }
        continue;
      }
      if (rc < 0) {
        if (cancelled()) {
          return std::nullopt;
        }
        throw SourceError("read failed: " + av_error(rc));
      }
      const bool is_video = packet_->stream_index == stream_index_;
      const int sent = is_video ? avcodec_send_packet(codec_.get(), packet_.get()) : 0;
      av_packet_unref(packet_.get());
      if (sent < 0 && sent != AVERROR(EAGAIN) && sent != AVERROR_EOF) {
        throw SourceError("decode failed: " + av_error(sent));
      }
    }
    return std::nullopt;
  }

  void interrupt() noexcept { interrupted_.store(true); }
  [[nodiscard]] bool hardware_decoding() const noexcept { return hw_pix_fmt_ != AV_PIX_FMT_NONE; }

 private:
  static int interrupt_callback(void* opaque) {
    const auto* self = static_cast<const Impl*>(opaque);
    if (self->cancelled()) {
      return 1;
    }
    return Clock::now().time_since_epoch().count() > self->deadline_.load() ? 1 : 0;
  }

  [[nodiscard]] bool cancelled() const noexcept {
    return interrupted_.load() || (options_.cancel != nullptr && options_.cancel->load());
  }

  [[nodiscard]] std::int64_t deadline_from_now() const {
    return (Clock::now() + std::chrono::milliseconds(options_.read_timeout_ms))
        .time_since_epoch()
        .count();
  }

  void open(const std::string& url) {
    AVFormatContext* ctx = avformat_alloc_context();
    if (ctx == nullptr) {
      throw SourceError("out of memory");
    }
    ctx->interrupt_callback.callback = &Impl::interrupt_callback;
    ctx->interrupt_callback.opaque = this;
    deadline_.store(deadline_from_now());

    Dict opts;
    if (url.rfind("rtsp://", 0) == 0 || url.rfind("rtsps://", 0) == 0) {
      if (options_.tcp) {
        av_dict_set(&opts.d, "rtsp_transport", "tcp", 0);
      }
      av_dict_set(&opts.d, "stimeout", std::to_string(options_.read_timeout_ms * 1000).c_str(), 0);
    }
    const int rc =
        avformat_open_input(&ctx, url.c_str(), nullptr, &opts.d);  // frees ctx on failure
    if (rc < 0) {
      throw SourceError("cannot open '" + core::redact_url(url) + "': " + av_error(rc));
    }
    format_.reset(ctx);
    if (const int info = avformat_find_stream_info(format_.get(), nullptr); info < 0) {
      throw SourceError("no stream information: " + av_error(info));
    }

    const AVCodec* codec = nullptr;
    stream_index_ = av_find_best_stream(format_.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (stream_index_ < 0 || codec == nullptr) {
      throw SourceError("no video stream in '" + core::redact_url(url) + "'");
    }
    // libav exposes the streams as a C array; the index comes from av_find_best_stream.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    const AVStream* stream = format_->streams[stream_index_];
    time_base_ = av_q2d(stream->time_base);
    const double avg = av_q2d(stream->avg_frame_rate);
    nominal_fps_ = avg > 0.0 ? avg : 25.0;

    codec_.reset(avcodec_alloc_context3(codec));
    if (!codec_) {
      throw SourceError("out of memory");
    }
    if (avcodec_parameters_to_context(codec_.get(), stream->codecpar) < 0) {
      throw SourceError("bad codec parameters");
    }
    codec_->thread_count = options_.decode_threads;
    setup_hardware(codec);
    if (const int o = avcodec_open2(codec_.get(), codec, nullptr); o < 0) {
      throw SourceError("cannot open decoder: " + av_error(o));
    }

    frame_.reset(av_frame_alloc());
    sw_frame_.reset(av_frame_alloc());
    packet_.reset(av_packet_alloc());
    if (!frame_ || !sw_frame_ || !packet_) {
      throw SourceError("out of memory");
    }
    interval_ = options_.target_fps > 0.0 ? 1.0 / options_.target_fps : 0.0;
    preview_interval_ = options_.preview_fps > 0.0 ? 1.0 / options_.preview_fps : 0.0;
  }

  // ""/off/false/none = software, "auto" = first device that works (cuda, vaapi, qsv), else one
  // FFmpeg device type name. A device that cannot be used is never fatal: decoding falls back to
  // the CPU.
  void setup_hardware(const AVCodec* codec) {
    if (options_.hwaccel.empty() || options_.hwaccel == "off" || options_.hwaccel == "false" ||
        options_.hwaccel == "none") {
      return;
    }
    if (options_.hwaccel == kAutoHwaccel) {
      for (const std::string_view candidate : kAutoCandidates) {
        if (try_hardware(codec, std::string(candidate))) {
          return;
        }
      }
      kLog.info("no hardware decoder found; using software decoding");
      return;
    }
    if (av_hwdevice_find_type_by_name(options_.hwaccel.c_str()) == AV_HWDEVICE_TYPE_NONE) {
      throw SourceError("unknown hardware acceleration '" + options_.hwaccel + "'");
    }
    if (!try_hardware(codec, options_.hwaccel)) {
      kLog.warn("hardware decoding '" + options_.hwaccel +
                "' is not available here; using software decoding");
    }
  }

  // Enables the named device for this decoder; returns false (and changes nothing) when the codec
  // or the device does not support it.
  bool try_hardware(const AVCodec* codec, const std::string& name) {
    const AVHWDeviceType type = av_hwdevice_find_type_by_name(name.c_str());
    if (type == AV_HWDEVICE_TYPE_NONE) {
      return false;
    }
    AVPixelFormat hw_fmt = AV_PIX_FMT_NONE;
    for (int i = 0;; ++i) {
      const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
      if (cfg == nullptr) {
        break;
      }
      if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) != 0 &&
          cfg->device_type == type) {
        hw_fmt = cfg->pix_fmt;
        break;
      }
    }
    if (hw_fmt == AV_PIX_FMT_NONE) {
      return false;
    }
    // The device path names a render node (vaapi, qsv); cuda picks its GPU by ordinal.
    const bool use_path = !options_.hwaccel_device.empty() && name != "cuda";
    AVBufferRef* device = nullptr;
    if (av_hwdevice_ctx_create(&device, type, use_path ? options_.hwaccel_device.c_str() : nullptr,
                               nullptr, 0) < 0) {
      return false;
    }
    hw_device_.reset(device);
    hw_pix_fmt_ = hw_fmt;
    codec_->hw_device_ctx = av_buffer_ref(hw_device_.get());
    codec_->opaque = &hw_pix_fmt_;
    codec_->get_format = &pick_hw_format;
    kLog.info("hardware decoding enabled: " + name);
    return true;
  }

  void rewind() {
    // Keep stream time increasing across loops so the gate and tracker clocks never run backwards.
    pts_offset_ = last_pts_ + (interval_ > 0.0 ? interval_ : 1.0 / nominal_fps_);
    first_loop_pts_ = -1.0;
    next_emit_ = pts_offset_;
    next_preview_ = pts_offset_;
    if (av_seek_frame(format_.get(), stream_index_, 0, AVSEEK_FLAG_BACKWARD) < 0) {
      throw SourceError("cannot loop: seek failed");
    }
    avcodec_flush_buffers(codec_.get());
  }

  // Pulls decoded frames until one is due according to target_fps; converts only that one.
  std::optional<Frame> receive() {
    for (;;) {
      const int rc = avcodec_receive_frame(codec_.get(), frame_.get());
      if (rc == AVERROR(EAGAIN)) {
        return std::nullopt;
      }
      if (rc == AVERROR_EOF) {
        end_of_stream_ = true;
        return std::nullopt;
      }
      if (rc < 0) {
        throw SourceError("decode failed: " + av_error(rc));
      }

      const std::int64_t ts = frame_->best_effort_timestamp;
      double pts = ts == kNoTimestamp ? last_pts_ + 1.0 / nominal_fps_
                                      : static_cast<double>(ts) * time_base_;
      if (first_loop_pts_ < 0.0) {
        first_loop_pts_ = pts;
      }
      pts = pts - first_loop_pts_ + pts_offset_;
      last_pts_ = pts;

      const bool analysis_due = interval_ <= 0.0 || pts + 1e-6 >= next_emit_;
      const bool preview_due = preview_interval_ > 0.0 && pts + 1e-6 >= next_preview_;
      if (!analysis_due && !preview_due) {
        av_frame_unref(frame_.get());
        continue;
      }
      // Next emission one interval after this one, but never in the past (stream stalls resync).
      if (analysis_due && interval_ > 0.0) {
        next_emit_ = std::max(next_emit_ + interval_, pts + 0.5 * interval_);
      }
      if (preview_due) {
        next_preview_ = std::max(next_preview_ + preview_interval_, pts + 0.5 * preview_interval_);
      }
      pace(pts);
      if (cancelled()) {  // interrupted while waiting for the frame's due time: do not deliver it
        av_frame_unref(frame_.get());
        return std::nullopt;
      }
      // Only a frame that is going to be delivered leaves the GPU (at 5 fps, not at the camera's
      // 30).
      const AVFrame* source = frame_.get();
      if (hw_pix_fmt_ != AV_PIX_FMT_NONE && frame_->format == hw_pix_fmt_) {
        av_frame_unref(sw_frame_.get());
        if (const int t = av_hwframe_transfer_data(sw_frame_.get(), frame_.get(), 0); t < 0) {
          throw SourceError("hardware frame transfer failed: " + av_error(t));
        }
        source = sw_frame_.get();
      }
      Frame out;
      out.bgr = convert(sws_, *source, options_.width, options_.height);
      if (analysis_due) {
        out.detail = detail_picture(*source);
      }
      out.pts_seconds = pts;
      out.analyze = analysis_due;
      av_frame_unref(frame_.get());
      return out;
    }
  }

  // The picture at `width` x `height` (BGR). Each caller keeps its own converter, so alternating
  // between two output sizes does not rebuild it every frame.
  static cv::Mat convert(SwsPtr& converter, const AVFrame& src, int width, int height) {
    converter.reset(sws_getCachedContext(
        converter.release(), src.width, src.height, static_cast<AVPixelFormat>(src.format), width,
        height, AV_PIX_FMT_BGR24, SWS_BILINEAR, nullptr, nullptr, nullptr));
    if (!converter) {
      throw SourceError("cannot create the pixel format converter");
    }
    cv::Mat bgr(height, width, CV_8UC3);
    const std::array<std::uint8_t*, 1> dst = {bgr.data};
    const std::array<int, 1> dst_stride = {static_cast<int>(bgr.step)};
    sws_scale(converter.get(), src.data, src.linesize, 0, src.height, dst.data(),
              dst_stride.data());
    return bgr;
  }

  // The camera's picture for plate reading: its own size, shrunk to detail_max_width when wider.
  // Empty when that would not be larger than the AI frame (nothing to gain).
  cv::Mat detail_picture(const AVFrame& src) {
    if (options_.detail_max_width <= 0 || src.width <= 0 || src.height <= 0) {
      return {};
    }
    const int width = std::min(src.width, options_.detail_max_width);
    if (width <= options_.width) {
      return {};
    }
    const int height = std::max(
        2, static_cast<int>(std::lround(static_cast<double>(src.height) * width / src.width)) &
               ~1);  // even: the chroma planes need it
    return convert(sws_detail_, src, width, height);
  }

  // File playback at real speed (a stand-in for a live camera); interruptible.
  void pace(double pts) {
    if (!options_.realtime) {
      return;
    }
    if (!clock_started_) {
      clock_started_ = true;
      clock_origin_ = Clock::now();
      pts_origin_ = pts;
    }
    const auto due = clock_origin_ + std::chrono::duration_cast<Clock::duration>(
                                         std::chrono::duration<double>(pts - pts_origin_));
    while (!cancelled() && Clock::now() < due) {
      std::this_thread::sleep_for(
          std::min<Clock::duration>(due - Clock::now(), std::chrono::milliseconds(50)));
    }
  }

  SourceOptions options_;
  FormatPtr format_;
  CodecPtr codec_;
  FramePtr frame_;
  FramePtr sw_frame_;
  PacketPtr packet_;
  SwsPtr sws_;
  SwsPtr sws_detail_;
  BufferPtr hw_device_;
  AVPixelFormat hw_pix_fmt_{AV_PIX_FMT_NONE};
  int stream_index_{-1};
  double time_base_{0.0};
  double nominal_fps_{25.0};
  double interval_{0.0};
  double next_emit_{0.0};
  double preview_interval_{0.0};
  double next_preview_{0.0};
  double last_pts_{0.0};
  double pts_offset_{0.0};
  double first_loop_pts_{-1.0};
  bool end_of_stream_{false};
  bool clock_started_{false};
  Clock::time_point clock_origin_;
  double pts_origin_{0.0};
  std::atomic<bool> interrupted_{false};
  std::atomic<std::int64_t> deadline_{0};
};

FfmpegSource::FfmpegSource(const std::string& url, const SourceOptions& options)
    : impl_(std::make_unique<Impl>(url, options)) {}

FfmpegSource::~FfmpegSource() = default;

std::optional<Frame> FfmpegSource::next() { return impl_->next(); }

void FfmpegSource::interrupt() noexcept { impl_->interrupt(); }

bool FfmpegSource::hardware_decoding() const noexcept { return impl_->hardware_decoding(); }

std::unique_ptr<IFrameSource> open_ffmpeg_source(const std::string& url,
                                                 const SourceOptions& options) {
  return std::make_unique<FfmpegSource>(url, options);
}

}  // namespace sentinel::ingest
