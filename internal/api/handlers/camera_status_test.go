package handlers

import "testing"

func TestCameraStatusesAreNormalisedAndUnknownOnesRefused(t *testing.T) {
	for in, want := range map[string]string{"active": "active", "inactive": "inactive", " Active ": "active", "INACTIVE": "inactive"} {
		if got, ok := normalizeCameraStatus(in); !ok || got != want {
			t.Errorf("normalizeCameraStatus(%q) = %q, %v; want %q", in, got, ok, want)
		}
	}
	// "error" is a database value nothing sets; the API only switches cameras on and off.
	for _, bad := range []string{"", "on", "off", "error", "enabled"} {
		if got, ok := normalizeCameraStatus(bad); ok {
			t.Errorf("normalizeCameraStatus(%q) accepted as %q", bad, got)
		}
	}
}
