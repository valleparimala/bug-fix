package handlers

// onvif_helpers.go
// Raw SOAP/XML ONVIF calls with WS-Security UsernameToken auth.
// Dahua (and most IP cameras) require credentials inside the SOAP
// envelope, not as HTTP Basic Auth.

import (
	"bytes"
	"crypto/rand"
	"crypto/sha1"
	"encoding/base64"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"net/http"
	"strings"
	"time"
)

// errONVIFUnauthorized is the one ONVIF failure that is about the credentials. Devices report it as
// HTTP 401 or, just as often, as a SOAP fault (ter:NotAuthorized) with HTTP 400 or 500.
var errONVIFUnauthorized = errors.New("ONVIF rejected the username/password")

// ── WS-Security header ───────────────────────────────────
// Dahua requires: PasswordDigest = Base64(SHA1(nonce + created + password))

func wsSecHeader(username, password string) string {
	// The nonce is the replay protection: it must be unpredictable, so crypto/rand (which on Go 1.24+
	// never returns an error), not math/rand.
	nonce := make([]byte, 16)
	rand.Read(nonce)
	created := time.Now().UTC().Format("2006-01-02T15:04:05Z")
	nonceB64 := base64.StdEncoding.EncodeToString(nonce)

	// digest = Base64(SHA1(nonce_raw + created + password))
	h := sha1.New()
	h.Write(nonce)
	h.Write([]byte(created))
	h.Write([]byte(password))
	digest := base64.StdEncoding.EncodeToString(h.Sum(nil))

	return fmt.Sprintf(`<s:Header>
  <Security xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd"
            xmlns:wsu="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">
    <UsernameToken>
      <Username>%s</Username>
      <Password Type="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest">%s</Password>
      <Nonce EncodingType="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary">%s</Nonce>
      <wsu:Created>%s</wsu:Created>
    </UsernameToken>
  </Security>
</s:Header>`, username, digest, nonceB64, created)
}

// ── SOAP envelope ─────────────────────────────────────────

func buildSOAP(username, password, bodyContent string) string {
	return fmt.Sprintf(`<?xml version="1.0" encoding="UTF-8"?>
<s:Envelope
  xmlns:s="http://www.w3.org/2003/05/soap-envelope"
  xmlns:trt="http://www.onvif.org/ver10/media/wsdl"
  xmlns:tt="http://www.onvif.org/ver10/schema">
%s
<s:Body>%s</s:Body>
</s:Envelope>`, wsSecHeader(username, password), bodyContent)
}

// ── HTTP POST ─────────────────────────────────────────────

func soapPost(serviceURL, username, password, bodyContent string) ([]byte, error) {
	payload := buildSOAP(username, password, bodyContent)

	req, err := http.NewRequest("POST", serviceURL, bytes.NewBufferString(payload))
	if err != nil {
		return nil, err
	}
	req.Header.Set("Content-Type", `application/soap+xml; charset=utf-8`)

	client := &http.Client{Timeout: 10 * time.Second}
	resp, err := client.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()

	data, err := io.ReadAll(resp.Body)
	if err != nil {
		return nil, err
	}
	if resp.StatusCode == 401 || bytes.Contains(data, []byte("NotAuthorized")) {
		return nil, errONVIFUnauthorized
	}
	if resp.StatusCode >= 400 {
		return nil, fmt.Errorf("ONVIF HTTP %d: %s", resp.StatusCode, string(data))
	}
	return data, nil
}

// ── Strip XML namespaces for easier parsing ───────────────

func stripNS(s string) string {
	s = strings.ReplaceAll(s, "trt:", "")
	s = strings.ReplaceAll(s, "tds:", "")
	s = strings.ReplaceAll(s, "tt:", "")
	s = strings.ReplaceAll(s, "env:", "")
	s = strings.ReplaceAll(s, "soap:", "")
	return s
}

// ── GetProfiles ───────────────────────────────────────────

type onvifProfile struct {
	Token  string `xml:"token,attr"`
	Name   string `xml:"Name"`
	Width  int    `xml:"VideoEncoderConfiguration>Resolution>Width"`
	Height int    `xml:"VideoEncoderConfiguration>Resolution>Height"`
}

type getProfilesResponse struct {
	XMLName  xml.Name       `xml:"Envelope"`
	Profiles []onvifProfile `xml:"Body>GetProfilesResponse>Profiles"`
}

// mediaURL is what onvifMediaURL returned for the device.
func onvifGetProfiles(mediaURL, username, password string) ([]onvifProfile, error) {
	body := `<trt:GetProfiles/>`

	raw, err := soapPost(mediaURL, username, password, body)
	if err != nil {
		return nil, err
	}

	var result getProfilesResponse
	if err := xml.Unmarshal([]byte(stripNS(string(raw))), &result); err != nil {
		return nil, fmt.Errorf("parse GetProfiles response: %w\nraw: %s", err, string(raw))
	}
	if len(result.Profiles) == 0 {
		return nil, fmt.Errorf("no profiles returned — check ONVIF media service path")
	}
	return result.Profiles, nil
}

// ── GetStreamUri ──────────────────────────────────────────

type getStreamUriResponse struct {
	XMLName xml.Name `xml:"Envelope"`
	URI     string   `xml:"Body>GetStreamUriResponse>MediaUri>Uri"`
}

func onvifGetStreamUri(mediaURL, username, password, profileToken string) (string, error) {
	body := fmt.Sprintf(`
<trt:GetStreamUri>
  <trt:StreamSetup>
    <tt:Stream>RTP-Unicast</tt:Stream>
    <tt:Transport>
      <tt:Protocol>RTSP</tt:Protocol>
    </tt:Transport>
  </trt:StreamSetup>
  <trt:ProfileToken>%s</trt:ProfileToken>
</trt:GetStreamUri>`, profileToken)

	raw, err := soapPost(mediaURL, username, password, body)
	if err != nil {
		return "", err
	}

	var result getStreamUriResponse
	if err := xml.Unmarshal([]byte(stripNS(string(raw))), &result); err != nil {
		return "", fmt.Errorf("parse GetStreamUri response: %w\nraw: %s", err, string(raw))
	}
	if result.URI == "" {
		return "", fmt.Errorf("empty URI in response: %s", string(raw))
	}
	return result.URI, nil
}

// ── GetDeviceInformation (NVR Hardware Specs) ──

type onvifDeviceInfo struct {
	Manufacturer    string `xml:"Body>GetDeviceInformationResponse>Manufacturer"`
	Model           string `xml:"Body>GetDeviceInformationResponse>Model"`
	FirmwareVersion string `xml:"Body>GetDeviceInformationResponse>FirmwareVersion"`
	SerialNumber    string `xml:"Body>GetDeviceInformationResponse>SerialNumber"`
}

func onvifGetDeviceInfo(host, username, password string) (*onvifDeviceInfo, error) {
	url := fmt.Sprintf("http://%s/onvif/device_service", host)
	body := `<tds:GetDeviceInformation xmlns:tds="http://www.onvif.org/ver10/device/wsdl"/>`

	raw, err := soapPost(url, username, password, body)
	if err != nil {
		return nil, err
	}

	var result onvifDeviceInfo
	clean := strings.ReplaceAll(string(raw), "tds:", "")
	if err := xml.Unmarshal([]byte(clean), &result); err != nil {
		return nil, fmt.Errorf("parse device info: %w", err)
	}
	return &result, nil
}
