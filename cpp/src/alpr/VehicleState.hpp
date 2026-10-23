#pragma once
// Phase 2: per-vehicle state. Ports the `VehicleState` dataclass from demo_paddle.py.

#include <string>
#include <vector>

#include "alpr/PlateVoter.hpp"

namespace sentinel::alpr {

struct IntBox {
  int x1{0};
  int y1{0};
  int x2{0};
  int y2{0};
};

struct VehicleState {
  std::string stable_id;
  std::string camera_id;
  int track_id{0};
  double first_seen{0.0};
  double last_seen{0.0};
  IntBox bbox;

  // Class voting over the last `category_buffer_size` frames.
  std::vector<std::string> category_buffer;
  std::string final_category{"unknown"};

  PlateVoter plates;  // plate voting + lock

  // OCR budget
  int frames_seen{0};
  int last_ocr_frame{0};
  int ocr_reads{0};

  // Publish state (used by EventGate).
  bool published_initial{false};
  bool has_plate{false};
  double last_published{0.0};
};

}  // namespace sentinel::alpr
