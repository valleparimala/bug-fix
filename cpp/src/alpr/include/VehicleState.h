#pragma once
// Phase 2: per-vehicle state. Ports the `VehicleState` dataclass from demo_paddle.py.

#include <string>
#include <vector>

#include "ParkedDetector.h"
#include "PlateConsensus.h"
#include "PlateVoter.h"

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

  // Farthest the box centre has been from where this vehicle was first seen, as a fraction of the
  // frame diagonal. A false detection on a fixed object (a booth, a sign) stays near zero.
  double origin_x{0.0};
  double origin_y{0.0};
  bool has_origin{false};
  double travel{0.0};

  // Class voting over the last `category_buffer_size` frames.
  std::vector<std::string> category_buffer;
  std::string final_category{"unknown"};

  PlateVoter plates;         // plate voting + lock
  PlateConsensus consensus;  // recent OCR reads, for a lock when no read repeats exactly

  // Best unconfirmed OCR result for the Review Queue.
    // Best unconfirmed OCR result for the Review Queue.
  std::string ocr_candidate;
  double ocr_candidate_confidence{0.0};

  // Last OCR candidate that triggered event publishing.
  std::string published_ocr_candidate;
  double published_ocr_candidate_confidence{0.0};
  // OCR budget
  int frames_seen{0};
  int last_ocr_frame{0};
  int ocr_reads{0};

  // Plate-detector budget (PLATE_ATTEMPTS_*): runs since the budget started, the frame of the last
  // one, and the box area (px) when the budget started; a much larger box starts a new one.
  int plate_attempts{0};
  int last_plate_attempt_frame{0};
  double plate_budget_area{0.0};

  // Publish state (used by EventGate).
  bool published_initial{false};
  bool has_plate{false};
  double last_published{0.0};

  ParkedState parking;  // parked or moving (ParkedDetector)
};

}  // namespace sentinel::alpr
