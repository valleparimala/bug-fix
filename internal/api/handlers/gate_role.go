package handlers

import "strings"

// gateRoleError is the answer to a camera request with an unknown gate role.
const gateRoleError = "gate_role must be general, entry or exit"

// normalizeGateRole returns the stored form of a camera's gate role ("general", "entry" or "exit", any
// case and surrounding spaces accepted) and whether it is one of them. Anything else is refused: the
// archiver only opens and closes vehicle sessions for these three, so a typo such as "gate" would
// silently stop every entry and exit of that camera from being recorded.
func normalizeGateRole(role string) (string, bool) {
	switch r := strings.ToLower(strings.TrimSpace(role)); r {
	case "general", "entry", "exit":
		return r, true
	default:
		return "", false
	}
}
