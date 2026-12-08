package handlers

// onvif_host.go
// Where discovery talks to the device. ONVIF names no port: the device service lives wherever the
// device's web server does (80 on Hikvision/Dahua/Uniview, 8899 on XM/ESEE OEM cameras, 8000 on
// Reolink, 2020 on Tapo). The operator types host or host:port; 80 is only the fallback when
// nothing says otherwise.

import (
	"errors"
	"fmt"
	"net"
	"strconv"
	"strings"
)

const defaultONVIFPort = 80

// parseONVIFEndpoint splits what the operator typed (IPv4 or hostname, optionally :port) and the
// optional port field into host and port. A port given both ways must agree; neither means 80.
func parseONVIFEndpoint(address string, portField int) (string, int, error) {
	address = strings.TrimSpace(address)
	switch {
	case address == "":
		return "", 0, errors.New("IP address or hostname is required")
	case strings.Contains(address, "/"):
		return "", 0, fmt.Errorf("%q: type the address only, without http:// or a path", address)
	}

	host, port := address, 0
	if h, p, err := net.SplitHostPort(address); err == nil {
		n, convErr := strconv.Atoi(p)
		if convErr != nil || !validPort(n) {
			return "", 0, fmt.Errorf("port %q must be a number from 1 to 65535", p)
		}
		host, port = h, n
	} else if strings.Contains(address, ":") {
		return "", 0, fmt.Errorf("%q is not host or host:port", address)
	}
	if host == "" || strings.ContainsAny(host, " @") {
		return "", 0, fmt.Errorf("%q is not host or host:port", address)
	}

	switch {
	case portField == 0:
		if port == 0 {
			port = defaultONVIFPort
		}
	case !validPort(portField):
		return "", 0, fmt.Errorf("port %d must be from 1 to 65535", portField)
	case port != 0 && port != portField:
		return "", 0, fmt.Errorf("the address says port %d and the port field says %d; give one", port, portField)
	default:
		port = portField
	}
	return host, port, nil
}

func validPort(n int) bool { return n >= 1 && n <= 65535 }
