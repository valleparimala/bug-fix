package handlers

// onvif_errors.go
// What the dashboard is told when discovery fails. On site the usual failure is a device that does
// not answer at all (wrong IP, or ONVIF on another port than the one tried); that is not a
// credentials problem and must not be reported as one.

import (
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"strings"
)

// maxONVIFDetail bounds how much of a raw ONVIF error (often a page of XML or HTML) reaches the screen.
const maxONVIFDetail = 160

// discoverFailure maps an error from one of the ONVIF calls to the HTTP status and the message shown
// to the operator. 401 only when the device itself refused the credentials; everything else is 502.
func discoverFailure(host string, err error) (int, string) {
	var urlErr *url.Error
	switch {
	case errors.Is(err, errONVIFUnauthorized):
		return http.StatusUnauthorized, "Authentication failed. Verify the ONVIF username and password."
	case errors.As(err, &urlErr):
		// client.Do failed: connection refused, no route, timeout. Nothing spoke to us.
		return http.StatusBadGateway, fmt.Sprintf("Nothing answered at %s. Check the IP address and the ONVIF port (many cameras use 8899 or 8080 instead of 80).", host)
	default:
		// Something answered, but not as ONVIF: an HTTP error page, a SOAP fault, unparsable XML.
		return http.StatusBadGateway, fmt.Sprintf("%s answered, but not as an ONVIF device: %s", host, firstLine(err.Error(), maxONVIFDetail))
	}
}

// firstLine keeps the first line of s, cut to n characters.
func firstLine(s string, n int) string {
	if i := strings.IndexByte(s, '\n'); i >= 0 {
		s = s[:i]
	}
	if len(s) > n {
		s = s[:n] + "…"
	}
	return s
}
