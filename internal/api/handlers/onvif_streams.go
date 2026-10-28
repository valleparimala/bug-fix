package handlers

// onvif_streams.go
// An NVR reports one ONVIF profile per stream, so a channel shows up twice (main + sub). The
// dashboard keeps the high-resolution stream as rtsp_url and the low-resolution one as ai_rtsp_url:
// the edge service reads ai_rtsp_url for inference and the live view, so the AI never decodes 1080p/4K.

import (
	"regexp"
	"strconv"
)

type streamCandidate struct {
	URL    string
	Name   string
	Width  int
	Height int
}

type streamPair struct {
	Channel string // channel number as the NVR names it; empty for an unrecognised URL scheme
	Name    string // profile name of the main stream
	Main    string // highest-resolution stream
	AI      string // lowest-resolution stream; empty when the channel offers only one
}

var (
	dahuaChannel = regexp.MustCompile(`channel=(\d+)`)
	dahuaSubtype = regexp.MustCompile(`subtype=(\d+)`)
	hikChannel   = regexp.MustCompile(`(?i)/streaming/channels/(\d+)`)
)

// channelAndHint returns the channel an RTSP URL belongs to and how far down the quality ladder it is
// (0 = main stream). Dahua/Amcrest: channel=N&subtype=S. Hikvision: /Streaming/Channels/<N><SS>.
func channelAndHint(url string) (channel string, hint int, ok bool) {
	if m := dahuaChannel.FindStringSubmatch(url); m != nil {
		if s := dahuaSubtype.FindStringSubmatch(url); s != nil {
			hint, _ = strconv.Atoi(s[1])
		}
		return m[1], hint, true
	}
	if m := hikChannel.FindStringSubmatch(url); m != nil {
		id, _ := strconv.Atoi(m[1])
		if id >= 100 {
			return strconv.Itoa(id / 100), id%100 - 1, true
		}
	}
	return "", 0, false
}

// score orders streams of one channel: pixel count when the profile reports a resolution, otherwise
// the vendor's URL convention (a smaller stream index is a bigger picture).
func score(c streamCandidate, hint int) int {
	if c.Width > 0 && c.Height > 0 {
		return c.Width * c.Height
	}
	return 1_000_000_000 - hint*1000
}

// pairStreams groups the candidates by channel, in first-seen order, and picks each channel's main
// and AI stream. URLs of an unrecognised vendor are kept as they are, one channel per URL.
func pairStreams(cands []streamCandidate) []streamPair {
	type entry struct {
		c     streamCandidate
		score int
	}
	var order []string
	groups := map[string][]entry{}
	named := map[string]string{}
	for _, c := range cands {
		ch, hint, ok := channelAndHint(c.URL)
		key := "url:" + c.URL
		if ok {
			key = "ch:" + ch
			named[key] = ch
		}
		if _, seen := groups[key]; !seen {
			order = append(order, key)
		}
		groups[key] = append(groups[key], entry{c, score(c, hint)})
	}

	pairs := make([]streamPair, 0, len(order))
	for _, key := range order {
		g := groups[key]
		hi, lo := g[0], g[0]
		for _, e := range g[1:] {
			if e.score > hi.score {
				hi = e
			}
			if e.score < lo.score {
				lo = e
			}
		}
		p := streamPair{Channel: named[key], Name: hi.c.Name, Main: hi.c.URL}
		if lo.c.URL != hi.c.URL {
			p.AI = lo.c.URL
		}
		pairs = append(pairs, p)
	}
	return pairs
}
