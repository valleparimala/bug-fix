package alerting

import (
	"context"
	"log/slog"
	"sync"
	"time"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

// Engine matches detection events against alert rules and enforces cooldowns.
type Engine struct {
	mu        sync.Mutex
	cooldowns map[uuid.UUID]time.Time // rule ID → last alert time
}

func NewEngine() *Engine {
	return &Engine{cooldowns: make(map[uuid.UUID]time.Time)}
}

// Match returns the subset of rules that fire for the given event.
func (e *Engine) Match(ctx context.Context, event models.DetectionEvent, rules []models.AlertRule) []models.AlertRule {
	var matched []models.AlertRule
	now := time.Now()

	e.mu.Lock()
	defer e.mu.Unlock()

	for _, rule := range rules {
		if !rule.Enabled {
			continue
		}
		if !e.eventMatchesRule(event, rule) {
			continue
		}
		// Cooldown check
		if last, ok := e.cooldowns[rule.ID]; ok {
			if now.Before(last.Add(time.Duration(rule.CooldownSecs) * time.Second)) {
				slog.Debug("alert suppressed by cooldown", "rule", rule.Name)
				continue
			}
		}
		e.cooldowns[rule.ID] = now
		matched = append(matched, rule)
	}
	return matched
}

func (e *Engine) eventMatchesRule(event models.DetectionEvent, rule models.AlertRule) bool {
	// Camera filter
	if len(rule.CameraIDs) > 0 {
		camID, err := uuid.Parse(event.CameraID)
		if err != nil {
			return false
		}
		found := false
		for _, id := range rule.CameraIDs {
			if id == camID {
				found = true
				break
			}
		}
		if !found {
			return false
		}
	}

	// Situation type filter
	for _, sit := range event.Situations {
		for _, et := range rule.EventTypes {
			if string(sit) == et {
				return true
			}
		}
	}
	return false
}
