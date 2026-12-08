#pragma once
// Settings and counters of the edge service, shared by its parts (camera readers, event publisher,
// supervisor).

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include "FrameTypes.h"
#include "MotionGate.h"

namespace sentinel::edge {

struct EdgeOptions {
  std::size_t queue_capacity{8};  // frames waiting for inference, across all cameras (drop-oldest)
  bool motion_gate{true};
  // A video file that ends stops its camera instead of being opened again (EDGE_FILES_ONCE, with
  // EDGE_LOOP_FILES off): offline runs such as the plate regression check.
  bool files_once{false};
  ingest::MotionGateParams motion;
  ingest::SourceOptions source;
  std::chrono::milliseconds directory_poll{5000};
  // At most this many cameras are read at once (MAX_ACTIVE_CAMERAS; 0 = no limit). See
  // CameraSelection.h for which ones.
  std::size_t max_cameras{0};
  std::chrono::milliseconds reconnect_delay{5000};
  std::chrono::milliseconds stats_interval{30000};
  int jpeg_quality{85};      // of the frame attached to published events
  double preview_fps{10.0};  // dashboard live-view images per second per camera (0 = off)
  int preview_width{
      1280};  // live-view picture width in pixels (0 = the AI frame size; 1280 = 720p)
  int preview_quality{80};                 // JPEG quality of those images
  double preview_idle_probe_seconds{2.0};  // nobody watching: one test picture this often (0 = off)
};

// Monotonic counters (a consistent-enough snapshot; each value is read atomically).
struct EdgeStats {
  std::uint64_t frames_read{0};     // delivered by sources
  std::uint64_t frames_gated{0};    // dropped by the motion gate (nothing moved)
  std::uint64_t frames_queued{0};   // handed to inference
  std::uint64_t frames_dropped{0};  // evicted from a full queue (inference too slow)
  std::uint64_t frames_inferred{0};
  std::uint64_t events_published{0};
  std::uint64_t event_failures{0};
  std::uint64_t source_errors{0};
  std::uint64_t inference_errors{0};
  std::size_t cameras_running{0};
  std::size_t cameras_left_out{0};  // switched on but not read: over max_cameras
  std::int64_t stream_lag_ms{0};    // latest camera: how far behind real time (0 = live)
};

// The live counters behind EdgeStats, written by several threads.
struct EdgeCounters {
  std::atomic<std::uint64_t> frames_read{0};
  std::atomic<std::uint64_t> frames_gated{0};
  std::atomic<std::uint64_t> frames_queued{0};
  std::atomic<std::uint64_t> frames_dropped{0};
  std::atomic<std::uint64_t> frames_inferred{0};
  std::atomic<std::uint64_t> events_published{0};
  std::atomic<std::uint64_t> event_failures{0};
  std::atomic<std::uint64_t> source_errors{0};
  std::atomic<std::uint64_t> inference_errors{0};
  // How far the newest frame is behind real time, in ms (wall time elapsed minus stream time
  // elapsed).
  std::atomic<std::int64_t> stream_lag_ms{0};
};

}  // namespace sentinel::edge
