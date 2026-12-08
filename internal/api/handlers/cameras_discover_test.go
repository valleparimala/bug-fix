package handlers

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

// Blank credentials are refused before anything is dialled: no made-up default login reaches the
// device, and the operator is told to fill the field rather than that the password is wrong.
func TestDiscoverRefusesBlankCredentialsWithoutDialling(t *testing.T) {
	h := &CameraHandler{} // no repo, no broker: the request must not get that far
	for name, body := range map[string]string{
		"no credentials": `{"ip_address":"192.0.2.1"}`,
		"blank user":     `{"ip_address":"192.0.2.1","username":" ","password":"x"}`,
		"blank password": `{"ip_address":"192.0.2.1","username":"admin","password":""}`,
	} {
		rec := httptest.NewRecorder()
		h.DiscoverNVR(rec, httptest.NewRequest(http.MethodPost, "/api/cameras/discover", strings.NewReader(body)))
		if rec.Code != http.StatusBadRequest || !strings.Contains(rec.Body.String(), "required") {
			t.Errorf("%s: got %d %s, want 400 saying the credentials are required", name, rec.Code, rec.Body.String())
		}
	}
}
