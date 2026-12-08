package handlers

import (
	"testing"

	"github.com/hanyaa/sentinel-ai/internal/models"
)

func TestStreamKeyIgnoresCredentialsOnly(t *testing.T) {
	const bare = "rtsp://192.168.1.10:554/cam/realmonitor?channel=1&subtype=0"
	for _, withCreds := range []string{
		"rtsp://admin:old@192.168.1.10:554/cam/realmonitor?channel=1&subtype=0",
		"rtsp://admin:n%40w@192.168.1.10:554/cam/realmonitor?channel=1&subtype=0",
		bare,
	} {
		if got := streamKey(withCreds); got != bare {
			t.Errorf("streamKey(%q) = %q, want %q", withCreds, got, bare)
		}
	}
	// A different channel, port or host is a different stream.
	for _, other := range []string{
		"rtsp://admin:old@192.168.1.10:554/cam/realmonitor?channel=2&subtype=0",
		"rtsp://admin:old@192.168.1.10:5544/cam/realmonitor?channel=1&subtype=0",
		"rtsp://admin:old@192.168.1.11:554/cam/realmonitor?channel=1&subtype=0",
	} {
		if streamKey(other) == bare {
			t.Errorf("streamKey(%q) collides with %q", other, bare)
		}
	}
}

// The site case: the NVR password was changed and discovery is run again. The switched-on, role-bearing
// row gets the new URL; nothing is added. Unchanged streams are kept; unknown ones are registered.
func TestPlanStreamRefreshesCredentialsInsteadOfDuplicating(t *testing.T) {
	existing := existingByStream([]models.Camera{
		{Name: "Gate IN", RTSPURL: "rtsp://admin:old@10.0.0.2:554/Streaming/Channels/101", Status: "active", GateRole: "entry"},
	})
	for _, tc := range []struct {
		url  string
		want streamAction
	}{
		{"rtsp://admin:old@10.0.0.2:554/Streaming/Channels/101", keepStream},
		{"rtsp://admin:new@10.0.0.2:554/Streaming/Channels/101", refreshCredentials},
		{"rtsp://viewer:x@10.0.0.2:554/Streaming/Channels/101", refreshCredentials},
		{"rtsp://admin:new@10.0.0.2:554/Streaming/Channels/201", registerStream},
	} {
		action, cam := planStream(existing, tc.url)
		if action != tc.want {
			t.Errorf("planStream(%q) = %v, want %v", tc.url, action, tc.want)
		}
		if tc.want != registerStream && (cam == nil || cam.Name != "Gate IN" || cam.GateRole != "entry") {
			t.Errorf("planStream(%q) did not return the registered camera: %+v", tc.url, cam)
		}
	}
}
