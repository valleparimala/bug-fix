#include "PipelineStats.h"

#include <iomanip>
#include <sstream>

namespace sentinel::pipeline {

std::string PipelineStats::avg_ms(const std::string& stage) const {
  const int n = calls(stage);
  if (n == 0) {
    return "-";
  }
  const auto it = seconds_.find(stage);
  std::ostringstream out;
  out << std::fixed << std::setprecision(0)
      << (it == seconds_.end() ? 0.0 : it->second) / n * 1000.0 << 'x' << n;
  return out.str();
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

  std::ostringstream head;
  head << std::fixed << std::setprecision(1) << "[STATS] in=" << counter("frames_in") / elapsed
       << "fps proc=" << counter("frames_proc") / elapsed
       << "fps drop(stride=" << counter("drop_stride") << " lag=" << counter("drop_lag")
       << " fps=" << counter("drop_fps") << ") tracks=" << tracks << " ocr=" << calls("ocr")
       << " skip(lock=" << counter("skip_lock") << " stride=" << counter("skip_stride")
       << " small=" << counter("skip_small") << " blur=" << counter("skip_blur")
       << " cap=" << counter("skip_cap") << " parked=" << counter("skip_parked")
       << " budget=" << counter("skip_budget") << ") two_line=" << counter("two_line") << " ";
  std::string line = head.str();
  line += "avg_ms decode=" + avg_ms("decode") + " det=" + avg_ms("det") +
          " trk=" + avg_ms("track") + " plate=" + avg_ms("plate") + " ocr=" + avg_ms("ocr") +
          " frame=" + avg_ms("frame");
  reset(now);
  return line;
}

}  // namespace sentinel::pipeline
