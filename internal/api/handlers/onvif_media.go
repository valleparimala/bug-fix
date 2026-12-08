package handlers

// onvif_media.go
// Where the media service lives. ONVIF fixes only the device service path (/onvif/device_service);
// the media service is wherever the device says in GetCapabilities: /onvif/media on Dahua,
// /onvif/Media on Hikvision, /onvif/media_service on XM/ESEE OEM cameras. The device is asked, and
// /onvif/media is the fallback when it does not answer.

import (
	"encoding/xml"
	"fmt"
	"log/slog"
	"net/url"
)

const defaultMediaPath = "/onvif/media"

type getCapabilitiesResponse struct {
	XMLName   xml.Name `xml:"Envelope"`
	MediaAddr string   `xml:"Body>GetCapabilitiesResponse>Capabilities>Media>XAddr"`
}

// onvifMediaURL returns the media service URL for the device at endpoint (host:port). Only the path
// of the advertised XAddr is used: devices behind NAT, or with a web port other than 80, often
// advertise an address that is not the one the operator can reach, and the typed one just worked
// for GetDeviceInformation.
func onvifMediaURL(endpoint, username, password string) string {
	fallback := "http://" + endpoint + defaultMediaPath
	body := `<tds:GetCapabilities xmlns:tds="http://www.onvif.org/ver10/device/wsdl"><tds:Category>Media</tds:Category></tds:GetCapabilities>`

	raw, err := soapPost("http://"+endpoint+"/onvif/device_service", username, password, body)
	if err != nil {
		slog.Debug("onvif GetCapabilities failed, using default media path", "host", endpoint, "err", err)
		return fallback
	}
	var result getCapabilitiesResponse
	if err := xml.Unmarshal([]byte(stripNS(string(raw))), &result); err != nil {
		slog.Debug("onvif GetCapabilities unparsable, using default media path", "host", endpoint, "err", err)
		return fallback
	}
	xaddr, err := url.Parse(result.MediaAddr)
	if err != nil || xaddr.Path == "" {
		slog.Debug("onvif GetCapabilities gave no media XAddr, using default media path", "host", endpoint, "xaddr", result.MediaAddr)
		return fallback
	}
	return fmt.Sprintf("http://%s%s", endpoint, xaddr.Path)
}
