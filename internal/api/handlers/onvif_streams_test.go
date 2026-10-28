package handlers

import (
	"encoding/xml"
	"testing"
)

func TestPairStreamsPicksMainAndAIByResolution(t *testing.T) {
	got := pairStreams([]streamCandidate{
		{URL: "rtsp://h/cam/realmonitor?channel=1&subtype=1", Width: 640, Height: 360},
		{URL: "rtsp://h/cam/realmonitor?channel=1&subtype=0", Width: 1920, Height: 1080},
		{URL: "rtsp://h/cam/realmonitor?channel=2&subtype=0", Width: 3840, Height: 2160},
		{URL: "rtsp://h/cam/realmonitor?channel=2&subtype=1", Width: 704, Height: 576},
	})
	if len(got) != 2 {
		t.Fatalf("want 2 channels, got %d", len(got))
	}
	if got[0].Main != "rtsp://h/cam/realmonitor?channel=1&subtype=0" || got[0].AI != "rtsp://h/cam/realmonitor?channel=1&subtype=1" {
		t.Errorf("channel 1: %+v", got[0])
	}
	if got[1].Main != "rtsp://h/cam/realmonitor?channel=2&subtype=0" || got[1].AI != "rtsp://h/cam/realmonitor?channel=2&subtype=1" {
		t.Errorf("channel 2: %+v", got[1])
	}
}

func TestPairStreamsHikvisionFallsBackToTheUrlConvention(t *testing.T) {
	got := pairStreams([]streamCandidate{
		{URL: "rtsp://h:554/Streaming/Channels/102"},
		{URL: "rtsp://h:554/Streaming/Channels/101"},
		{URL: "rtsp://h:554/Streaming/Channels/1001"},
		{URL: "rtsp://h:554/Streaming/Channels/1002"},
	})
	if len(got) != 2 {
		t.Fatalf("want 2 channels, got %d: %+v", len(got), got)
	}
	if got[0].Channel != "1" || got[0].Main != "rtsp://h:554/Streaming/Channels/101" || got[0].AI != "rtsp://h:554/Streaming/Channels/102" {
		t.Errorf("channel 1: %+v", got[0])
	}
	if got[1].Channel != "10" || got[1].Main != "rtsp://h:554/Streaming/Channels/1001" || got[1].AI != "rtsp://h:554/Streaming/Channels/1002" {
		t.Errorf("channel 10: %+v", got[1])
	}
}

func TestPairStreamsKeepsSingleAndUnknownStreams(t *testing.T) {
	got := pairStreams([]streamCandidate{
		{URL: "rtsp://h/cam/realmonitor?channel=3&subtype=0", Width: 1920, Height: 1080},
		{URL: "rtsp://h/live/main"},
		{URL: "rtsp://h/live/sub"},
	})
	if len(got) != 3 {
		t.Fatalf("want 3 entries, got %d", len(got))
	}
	for _, p := range got {
		if p.AI != "" {
			t.Errorf("no sub stream known, AI must stay empty: %+v", p)
		}
	}
}

func TestProfilesCarryTheirResolution(t *testing.T) {
	const reply = `<s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope"><s:Body><trt:GetProfilesResponse>
<trt:Profiles token="Profile_1"><tt:Name>mainStream</tt:Name><tt:VideoEncoderConfiguration token="v1">
<tt:Resolution><tt:Width>2560</tt:Width><tt:Height>1440</tt:Height></tt:Resolution></tt:VideoEncoderConfiguration></trt:Profiles>
<trt:Profiles token="Profile_2"><tt:Name>subStream</tt:Name><tt:VideoEncoderConfiguration token="v2">
<tt:Resolution><tt:Width>640</tt:Width><tt:Height>480</tt:Height></tt:Resolution></tt:VideoEncoderConfiguration></trt:Profiles>
</trt:GetProfilesResponse></s:Body></s:Envelope>`
	var got getProfilesResponse
	if err := xml.Unmarshal([]byte(stripNS(reply)), &got); err != nil {
		t.Fatal(err)
	}
	if len(got.Profiles) != 2 || got.Profiles[0].Width != 2560 || got.Profiles[1].Height != 480 {
		t.Fatalf("profiles: %+v", got.Profiles)
	}
}
