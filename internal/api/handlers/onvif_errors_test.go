package handlers

import (
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

// A port nobody listens on: the site case (ONVIF on another port than the one tried). It must be
// reported as "nothing answered", with the host:port, never as wrong credentials.
func TestDiscoverFailureUnreachableIsNotACredentialsError(t *testing.T) {
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	host := l.Addr().String()
	l.Close()

	_, err = soapPost("http://"+host+"/onvif/device_service", "u", "p", "<x/>")
	if err == nil {
		t.Fatal("expected a connection error")
	}
	status, msg := discoverFailure(host, err)
	if status != http.StatusBadGateway {
		t.Errorf("status = %d, want 502", status)
	}
	if !strings.Contains(msg, host) || !strings.Contains(msg, "ONVIF port") {
		t.Errorf("message %q should name %s and the ONVIF port", msg, host)
	}
}

func TestDiscoverFailureCredentialsRefusedIs401(t *testing.T) {
	for name, handler := range map[string]http.HandlerFunc{
		"http 401": func(w http.ResponseWriter, _ *http.Request) { w.WriteHeader(http.StatusUnauthorized) },
		"soap fault": func(w http.ResponseWriter, _ *http.Request) {
			w.WriteHeader(http.StatusBadRequest)
			w.Write([]byte(`<env:Envelope><env:Body><env:Fault><env:Code><env:Subcode><env:Value>ter:NotAuthorized</env:Value></env:Subcode></env:Code></env:Fault></env:Body></env:Envelope>`))
		},
	} {
		srv := httptest.NewServer(handler)
		_, err := soapPost(srv.URL+"/onvif/device_service", "u", "p", "<x/>")
		srv.Close()
		status, _ := discoverFailure("h", err)
		if status != http.StatusUnauthorized {
			t.Errorf("%s: status = %d, want 401", name, status)
		}
	}
}

// A device that answers with an error page (web UI on that port, ONVIF elsewhere): 502, and the page
// is cut short before it reaches the screen.
func TestDiscoverFailureNonONVIFAnswerIs502AndShort(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		w.WriteHeader(http.StatusNotFound)
		w.Write([]byte("<html>" + strings.Repeat("x", 500) + "\nsecond line</html>"))
	}))
	defer srv.Close()
	_, err := soapPost(srv.URL+"/onvif/device_service", "u", "p", "<x/>")
	status, msg := discoverFailure("h", err)
	if status != http.StatusBadGateway {
		t.Errorf("status = %d, want 502", status)
	}
	if !strings.Contains(msg, "not as an ONVIF device") || len(msg) > 260 || strings.Contains(msg, "second line") {
		t.Errorf("message not shortened: %d chars: %q", len(msg), msg)
	}
}
