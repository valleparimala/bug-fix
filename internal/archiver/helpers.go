package archiver

import (
	"strings"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/config"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

// vehicleClasses are the vehicle categories the C++ edge service reports, exactly as in
// cpp/src/pipeline/include/VehicleClasses.h, plus the older names "vehicle" and "auto_rickshaw". Incidents,
// severities and gate sessions all use this one list, so a category is never recognised in one place and
// dropped in another.
var vehicleClasses = map[string]bool{
	"car": true, "suv": true, "van": true, "bus": true, "motorcycle": true, "truck": true,
	"pickup_truck": true, "machinery_vehicle": true, "sports_car": true, "scooter": true, "tricycle": true,
	"fire_truck": true, "heavy_truck": true, "ambulance": true, "rickshaw": true,
	"vehicle": true, "auto_rickshaw": true,
}

func isVehicleClass(name string) bool { return vehicleClasses[name] }

func classifySeverity(situations []models.SituationLabel) models.Severity {
	for _, s := range situations {
		// Every vehicle at the gate is a critical event for this ALPR deployment.
		if isVehicleClass(string(s)) {
			return models.SeverityCritical
		}
		switch s {
		case "fire", "fight":
			return models.SeverityCritical
		case "smoke", "ppe-violation", "crowd":
			return models.SeverityWarning
		case "animal", "person":
			return models.SeverityLow
		}
	}
	return models.SeverityWarning
}

func severityPriority(sev models.Severity) int {
	switch sev {
	case models.SeverityCritical:
		return 2
	case models.SeverityWarning:
		return 1
	case models.SeverityLow:
		return 0
	}
	return 1 // Default fallback
}

func getMinArchivePriority() int {
	cfg := config.Load()
	envSev := cfg.MinArchiveSeverity
	switch strings.ToLower(envSev) {
	case "critical":
		return 2
	case "warning":
		return 1
	case "low":
		return 0
	}
	return 1 // Default to warning if empty or not configured
}

func firstSituation(situations []models.SituationLabel) models.SituationLabel {
	if len(situations) > 0 {
		return situations[0]
	}
	return "unknown"
}

func maxConfidence(dets []models.Detection) float64 {
	max := 0.0
	for _, d := range dets {
		if d.Confidence > max {
			max = d.Confidence
		}
	}
	return max
}

func unixToTime(ts float64) time.Time {
	sec := int64(ts)
	nsec := int64((ts - float64(sec)) * 1e9)
	return time.Unix(sec, nsec).UTC()
}

func parseOrZero(s string) uuid.UUID {
	id, _ := uuid.Parse(s)
	return id
}
