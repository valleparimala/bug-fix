package archiver

import "testing"

// Every category the C++ edge reports (cpp/src/pipeline/include/VehicleClasses.h) must reach incidents and
// gate sessions; five of them used to be dropped.
func TestEveryEdgeVehicleClassIsAVehicle(t *testing.T) {
	edge := []string{"car", "suv", "van", "bus", "motorcycle", "truck", "pickup_truck", "machinery_vehicle",
		"sports_car", "scooter", "tricycle", "fire_truck", "heavy_truck", "ambulance", "rickshaw"}
	for _, c := range edge {
		if !isVehicleClass(c) {
			t.Errorf("%q is not treated as a vehicle", c)
		}
	}
	for _, c := range []string{"person", "", "unknown", "plate"} {
		if isVehicleClass(c) {
			t.Errorf("%q must not be a vehicle", c)
		}
	}
}
