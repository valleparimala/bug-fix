#include "pipeline/PipelineStats.hpp"

#include <array>
#include <cstdio>

namespace sentinel::pipeline {

std::string PipelineStats::avg_ms(const std::string& stage) const {
  const int n = calls(stage);
  if (n == 0) {
    return "-";
  }
  const auto it = seconds_.find(stage);
  std::array<char, 48> buf{};
  std::snprintf(buf.data(), buf.size(), "%.0fx%d",
                (it == seconds_.end() ? 0.0 : it->second) / n * 1000.0, n);
  return buf.data();
}

void PipelineStats::reset(double now) {
  window_start_ = now;
  counts_.clear();
  seconds_.clear();
  calls_.clear();
}

std::optional<std::string> PipelineStats::maybe_flush(double now, std::size_t tracks) {
  if (!started_) {  // the first window starts with the first frame
    started_ = true;
    window_start_ = now;
    return std::nullopt;
  }
  const double elapsed = now - window_start_;
  if (interval_ <= 0.0 || elapsed < interval_) {
    return std::nullopt;
  }

  std::array<char, 320> head{};
  std::snprintf(head.data(), head.size(),
                "[STATS] in=%.1ffps proc=%.1ffps drop(stride=%d lag=%d fps=%d) tracks=%zu ocr=%d "
                "skip(lock=%d stride=%d small=%d blur=%d cap=%d) ",
                counter("frames_in") / elapsed, counter("frames_proc") / elapsed,
                counter("drop_stride"), counter("drop_lag"), counter("drop_fps"), tracks,
                calls("ocr"), counter("skip_lock"), counter("skip_stride"), counter("skip_small"),
                counter("skip_blur"), counter("skip_cap"));
  std::string line = head.data();
  line += "avg_ms decode=" + avg_ms("decode") + " det=" + avg_ms("det") +
          " trk=" + avg_ms("track") + " plate=" + avg_ms("plate") + " ocr=" + avg_ms("ocr") +
          " frame=" + avg_ms("frame");
  reset(now);
  return line;
}

}  // namespace sentinel::pipeline
