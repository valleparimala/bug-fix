package handlers

import (
	"encoding/base64"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

const capabilitiesReply = `<?xml version="1.0"?>
<env:Envelope xmlns:env="http://www.w3.org/2003/05/soap-envelope"><env:Body>
<tds:GetCapabilitiesResponse xmlns:tds="http://www.onvif.org/ver10/device/wsdl"><tds:Capabilities>
<tt:Media xmlns:tt="http://www.onvif.org/ver10/schema"><tt:XAddr>%s</tt:XAddr></tt:Media>
</tds:Capabilities></tds:GetCapabilitiesResponse></env:Body></env:Envelope>`

const profilesReply = `<env:Envelope xmlns:env="http://www.w3.org/2003/05/soap-envelope"><env:Body>
<trt:GetProfilesResponse xmlns:trt="http://www.onvif.org/ver10/media/wsdl"><trt:Profiles token="p1"><tt:Name xmlns:tt="http://www.onvif.org/ver10/schema">main</tt:Name></trt:Profiles></trt:GetProfilesResponse>
</env:Body></env:Envelope>`

// The site case: an OEM camera whose media service is not at /onvif/media. The device says where
// it is, and that path is used on the address the operator typed, not the one the device advertises.
func TestMediaURLComesFromGetCapabilitiesOnTheTypedHost(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/onvif/device_service":
			w.Write([]byte(strings.ReplaceAll(capabilitiesReply, "%s", "http://10.1.1.1:80/onvif/media_service")))
		case "/onvif/media_service":
			w.Write([]byte(profilesReply))
		default:
			http.NotFound(w, r)
		}
	}))
	defer srv.Close()
	endpoint := strings.TrimPrefix(srv.URL, "http://")

	mediaURL := onvifMediaURL(endpoint, "u", "p")
	if want := srv.URL + "/onvif/media_service"; mediaURL != want {
		t.Fatalf("media URL = %q, want %q", mediaURL, want)
	}
	profiles, err := onvifGetProfiles(mediaURL, "u", "p")
	if err != nil || len(profiles) != 1 || profiles[0].Token != "p1" {
		t.Errorf("GetProfiles on the discovered URL = %v, %v", profiles, err)
	}
}

// Without a usable answer (older firmware, a fault, an empty XAddr) the pre-existing /onvif/media is kept.
func TestMediaURLFallsBackToOnvifMedia(t *testing.T) {
	for name, handler := range map[string]http.HandlerFunc{
		"fault": func(w http.ResponseWriter, _ *http.Request) { w.WriteHeader(http.StatusInternalServerError) },
		"empty xaddr": func(w http.ResponseWriter, _ *http.Request) {
			w.Write([]byte(strings.ReplaceAll(capabilitiesReply, "%s", "")))
		},
		"not xml": func(w http.ResponseWriter, _ *http.Request) { w.Write([]byte("<html>")) },
	} {
		srv := httptest.NewServer(handler)
		endpoint := strings.TrimPrefix(srv.URL, "http://")
		got := onvifMediaURL(endpoint, "u", "p")
		srv.Close()
		if want := srv.URL + "/onvif/media"; got != want {
			t.Errorf("%s: media URL = %q, want %q", name, got, want)
		}
	}
}

// WS-Security replay protection depends on the nonce being unpredictable and fresh per request.
func TestWSSecurityNonceIsFreshAndRandom(t *testing.T) {
	nonceOf := func(header string) string {
		start := strings.Index(header, "Base64Binary\">") + len("Base64Binary\">")
		return header[start : start+strings.Index(header[start:], "<")]
	}
	a, b := nonceOf(wsSecHeader("u", "p")), nonceOf(wsSecHeader("u", "p"))
	if a == b {
		t.Fatalf("two requests got the same nonce %q", a)
	}
	if raw, err := base64.StdEncoding.DecodeString(a); err != nil || len(raw) != 16 {
		t.Errorf("nonce %q is not 16 random bytes: %v", a, err)
	}
}
