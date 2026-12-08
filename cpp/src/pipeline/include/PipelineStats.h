#pragma once
// Per-interval counters and stage timings for the periodic [STATS] log line (ports PipelineStats in
// demo_paddle.py). Not thread-safe: owned and used by the single inference thread.

#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace sentinel::pipeline {

class PipelineStats {
 public:
  // `interval_sec` <= 0 disables the log line (counters still work).
  explicit PipelineStats(double interval_sec, double start_time = 0.0)
      : interval_(interval_sec), window_start_(start_time) {}

  void count(const std::string& key) { ++counts_[key]; }

  // RAII stage timer: adds the elapsed time to `stage` when it goes out of scope.
  class Timer {
   public:
    Timer(PipelineStats& owner, std::string stage)
        : owner_(owner), stage_(std::move(stage)), start_(std::chrono::steady_clock::now()) {}
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    Timer(Timer&&) = delete;
    Timer& operator=(Timer&&) = delete;
    ~Timer() {
      owner_.seconds_[stage_] +=
          std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
      ++owner_.calls_[stage_];
    }

   private:
    PipelineStats& owner_;
    std::string stage_;
    std::chrono::steady_clock::time_point start_;
  };
  [[nodiscard]] Timer timer(std::string stage) { return {*this, std::move(stage)}; }

  [[nodiscard]] int counter(const std::string& key) const {
    const auto it = counts_.find(key);
    return it == counts_.end() ? 0 : it->second;
  }
  [[nodiscard]] int calls(const std::string& stage) const {
    const auto it = calls_.find(stage);
    return it == calls_.end() ? 0 : it->second;
  }

  // When the interval has elapsed: returns the formatted line and starts a new window.
  [[nodiscard]] std::optional<std::string> maybe_flush(double now, std::size_t tracks);

 private:
  [[nodiscard]] std::string avg_ms(const std::string& stage) const;
  void reset(double now);

  double interval_;
  double window_start_;
  bool started_{false};
  std::map<std::string, int> counts_;
  std::map<std::string, double> seconds_;
  std::map<std::string, int> calls_;
};

}  // namespace sentinel::pipeline
