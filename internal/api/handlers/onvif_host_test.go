package handlers

import "testing"

// The site case: a generic OEM camera with ONVIF on 8899. The port comes from the address or the
// field; with neither, 80 (what an ONVIF URL without a port means).
func TestONVIFEndpointTakesThePortFromTheAddressOrTheField(t *testing.T) {
	for _, tc := range []struct {
		address   string
		portField int
		host      string
		port      int
	}{
		{"192.168.5.220", 0, "192.168.5.220", 80},
		{" 192.168.5.220:8899 ", 0, "192.168.5.220", 8899},
		{"192.168.5.220", 8080, "192.168.5.220", 8080},
		{"192.168.5.220:8899", 8899, "192.168.5.220", 8899},
		{"nvr.plant.local", 0, "nvr.plant.local", 80},
		{"[fe80::1]:8899", 0, "fe80::1", 8899},
	} {
		host, port, err := parseONVIFEndpoint(tc.address, tc.portField)
		if err != nil || host != tc.host || port != tc.port {
			t.Errorf("parseONVIFEndpoint(%q, %d) = %q, %d, %v; want %q, %d", tc.address, tc.portField, host, port, err, tc.host, tc.port)
		}
	}
}

func TestONVIFEndpointRefusesWhatItCannotDial(t *testing.T) {
	for _, tc := range []struct {
		address   string
		portField int
	}{
		{"", 0},
		{"   ", 0},
		{":8899", 0},
		{"192.168.5.220:", 0},
		{"192.168.5.220:abc", 0},
		{"192.168.5.220:99999", 0},
		{"192.168.5.220", 70000},
		{"192.168.5.220", -1},
		{"192.168.5.220:8899", 8080}, // two different ports: do not guess which one was meant
		{"http://192.168.5.220", 0},
		{"192.168.5.220/onvif/device_service", 0},
		{"a:b:c", 0},
	} {
		if host, port, err := parseONVIFEndpoint(tc.address, tc.portField); err == nil {
			t.Errorf("parseONVIFEndpoint(%q, %d) = %q, %d; want an error", tc.address, tc.portField, host, port)
		}
	}
}
