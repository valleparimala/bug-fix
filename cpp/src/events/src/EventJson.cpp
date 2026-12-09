#include "EventJson.h"

#include <nlohmann/json.hpp>

namespace sentinel::events {
namespace {

using Json = nlohmann::ordered_json;  // keeps the Python worker's field order

Json to_value(const VehicleDetection& d) {
  Json j;
  j["class_name"] = d.class_name;
  j["confidence"] = d.confidence;
  j["bbox"] = {{"x", d.bbox.x}, {"y", d.bbox.y}, {"w", d.bbox.w}, {"h", d.bbox.h}};
  j["track_id"] = d.track_id;
  j["stable_vehicle_id"] = d.stable_vehicle_id;
    if (d.license_plate) {
    j["license_plate"] = *d.license_plate;
  }

  // Include unconfirmed OCR results for the Review Queue.
  if (!d.license_plate && !d.ocr_candidate.empty()) {
    j["ocr_candidate"] = d.ocr_candidate;
    j["ocr_candidate_confidence"] = d.ocr_candidate_confidence;
  }
  j["first_seen"] = d.first_seen;
  return j;
}

}  // namespace

std::string to_json(const DetectionEvent& e, bool include_frame) {
  Json j;
  j["event_id"] = e.event_id;
  j["camera_id"] = e.camera_id;
  j["timestamp"] = e.timestamp;
  j["detections"] = Json::array();
  for (const VehicleDetection& d : e.detections) {
    j["detections"].push_back(to_value(d));
  }
  j["situations"] = e.situations;
  j["is_alert"] = true;
  if (include_frame) {
    j["frame_data"] = e.frame_data;
  }
  j["frame_path"] = "";
  return j.dump();
}

}  // namespace sentinel::events
