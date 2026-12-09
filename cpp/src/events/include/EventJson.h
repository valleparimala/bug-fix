#pragma once
// Phase 5: the `events.detection` message (schema unchanged from the Python worker, so the Go
// archiver / API / dashboard keep working while workers are swapped).

#include <optional>
#include <string>
#include <vector>

#include "Geometry.h"

namespace sentinel::events {

struct VehicleDetection {
  std::string class_name;  // voted category, e.g. "car"
  double confidence{0.0};
  vision::PctBox bbox;  // whole percent of the frame
  int track_id{0};
  std::string stable_vehicle_id;
  std::optional<std::string> license_plate;  // only once locked
  double first_seen{0.0};

  // False while the vehicle is still a young track that has neither passed the maturity wait nor
  // found a plate; such detections are kept out of published events (they are mostly flicker).
  bool mature{true};

  // How far the plate vote has got ("none", "voting", "locked", "reverify"; see PlateStatus.h), or
  // "gave_up" (parked, every parked plate attempt used). For the logs only: not part of the
  // message, so the archiver / API schema is unchanged.
  std::string plate_status{"none"};

  // Unconfirmed OCR candidate for the Review Queue.
  std::string ocr_candidate;
  double ocr_candidate_confidence{0.0};
};

struct DetectionEvent {
  std::string event_id;
  std::string camera_id;
  double timestamp{0.0};
  std::vector<VehicleDetection> detections;
  std::vector<std::string> situations;
  std::string frame_data;  // base64 JPEG, passed through unchanged from the input message
};

// Serialises with the same field names as demo_paddle.py (is_alert always true, frame_path "").
// `include_frame=false` omits the (large) frame_data field, e.g. for MQTT.
[[nodiscard]] std::string to_json(const DetectionEvent& e, bool include_frame = true);

}  // namespace sentinel::events