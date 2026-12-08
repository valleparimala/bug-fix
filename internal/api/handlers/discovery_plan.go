package handlers

// discovery_plan.go
// What to do with each stream a device offers, against the cameras already registered. The same
// stream is the same camera whatever account was used to discover it: a changed NVR password must
// refresh the row the operator has already switched on and given a role, not add a twin that is off.

import (
	"net/url"

	"github.com/hanyaa/sentinel-ai/internal/models"
)

type streamAction int

const (
	registerStream     streamAction = iota // new camera, saved switched off
	keepStream                             // already registered as is
	refreshCredentials                     // registered with other credentials: update rtsp_url, keep everything else
)

// streamKey identifies a stream regardless of the credentials embedded in its URL.
func streamKey(rawURL string) string {
	u, err := url.Parse(rawURL)
	if err != nil {
		return rawURL
	}
	u.User = nil
	return u.String()
}

// existingByStream indexes registered cameras by streamKey.
func existingByStream(cams []models.Camera) map[string]*models.Camera {
	byKey := make(map[string]*models.Camera, len(cams))
	for i := range cams {
		byKey[streamKey(cams[i].RTSPURL)] = &cams[i]
	}
	return byKey
}

// planStream says what mainURL means against the registered cameras; the camera is returned for the
// two actions that concern an existing row.
func planStream(existing map[string]*models.Camera, mainURL string) (streamAction, *models.Camera) {
	cam, ok := existing[streamKey(mainURL)]
	switch {
	case !ok:
		return registerStream, nil
	case cam.RTSPURL == mainURL:
		return keepStream, cam
	default:
		return refreshCredentials, cam
	}
}
