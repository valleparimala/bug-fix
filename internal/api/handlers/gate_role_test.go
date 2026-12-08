package handlers

import "testing"

func TestGateRolesAreNormalisedAndUnknownOnesRefused(t *testing.T) {
	for in, want := range map[string]string{"general": "general", "entry": "entry", "exit": "exit", " Entry ": "entry", "EXIT": "exit"} {
		if got, ok := normalizeGateRole(in); !ok || got != want {
			t.Errorf("normalizeGateRole(%q) = %q, %v; want %q", in, got, ok, want)
		}
	}
	for _, bad := range []string{"", "none", "gate", "entry gate", "exit1"} {
		if got, ok := normalizeGateRole(bad); ok {
			t.Errorf("normalizeGateRole(%q) accepted as %q", bad, got)
		}
	}
}
