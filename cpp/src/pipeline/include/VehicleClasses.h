#pragma once
// The vehicle detector's class table: which class ids count as vehicles and what they are called.

#include <array>
#include <cstddef>
#include <string>

namespace sentinel::pipeline {

// Class ids of the vehicle model that count as vehicles (id 0 = person, 16 = number plate).
inline constexpr int kFirstVehicleClass = 1;
inline constexpr std::array<const char*, 15> kVehicleClassNames = {
    "car",         "suv",       "van",          "bus",
    "motorcycle",  "truck",     "pickup_truck", "machinery_vehicle",
    "sports_car",  "scooter",   "tricycle",     "fire_truck",
    "heavy_truck", "ambulance", "rickshaw"};

// nullptr when `class_id` is not a vehicle class.
[[nodiscard]] inline const char* vehicle_class_name(int class_id) {
  const int idx = class_id - kFirstVehicleClass;
  if (idx < 0 || idx >= static_cast<int>(kVehicleClassNames.size())) {
    return nullptr;
  }
  return kVehicleClassNames.at(static_cast<std::size_t>(idx));
}

// Tall vehicles carry a low, bumper-mounted plate: when they fill the frame the top is cropped.
[[nodiscard]] inline bool is_tall_vehicle(const std::string& category) {
  return category == "bus" || category == "truck" || category == "heavy_truck" ||
         category == "fire_truck";
}

}  // namespace sentinel::pipeline
