package config

import (
	"log/slog"
	"os"
	"strconv"
	"strings"

	"github.com/joho/godotenv"
)

type Config struct {
	AppEnv   string
	LogLevel string

	// API
	APIPort string
	// At most this many cameras are switched on (analysed by the edge); 0 = no limit. The edge reads
	// the same variable and never runs more, whatever the database says.
	MaxActiveCameras int

	// Database
	DatabaseURL string
	DBMaxConns  int
	DBMinConns  int

	// RabbitMQ
	RabbitMQURL                string
	RabbitMQExchange           string
	RabbitMQEventsAPIQueue     string
	RabbitMQEventsArchiveQueue string

	// Archiver
	MinEventFrames     int
	MinArchiveSeverity string
	// An incident session closes after this many seconds without an event for its vehicle. Keep it
	// above the longest wait the edge bridges (TRACK_PAUSE_CREDIT_SEC), or a vehicle waiting at a
	// barrier is split into two incidents.
	SessionIdleSeconds int

	// Sweeper
	SweepIntervalHours  int
	ProlongedAfterHours int

	// Snapshot cleanup (retention <= 0 disables it)
	SnapshotRetentionDays        int
	SnapshotCleanupIntervalHours int
}

func Load() *Config {
	_ = godotenv.Load()

	cfg := &Config{
		AppEnv:   getEnv("APP_ENV", "development"),
		LogLevel: getEnv("LOG_LEVEL", "info"),

		APIPort:          getEnv("API_PORT", "8000"),
		MaxActiveCameras: getInt("MAX_ACTIVE_CAMERAS", 4),

		DatabaseURL: getEnv("DATABASE_URL", "postgres://sentinel:sentinel_dev_password@localhost:5432/sentinel?sslmode=disable"),
		DBMaxConns:  getInt("DB_MAX_CONNS", 10),
		DBMinConns:  getInt("DB_MIN_CONNS", 2),

		RabbitMQURL:                getEnv("RABBITMQ_URL", "amqp://guest:guest@localhost:5672/"),
		RabbitMQExchange:           getEnv("RABBITMQ_EXCHANGE", "sentinel"),
		RabbitMQEventsAPIQueue:     getEnv("RABBITMQ_EVENTS_API_QUEUE", "api.events"),
		RabbitMQEventsArchiveQueue: getEnv("RABBITMQ_EVENTS_ARCHIVER_QUEUE", "archiver.events"),

		MinEventFrames:     getInt("MIN_EVENT_FRAMES", 5),
		MinArchiveSeverity: getEnv("MIN_ARCHIVE_SEVERITY", "warning"),
		SessionIdleSeconds: getInt("SESSION_IDLE_SECONDS", 15),

		SweepIntervalHours:  getInt("SWEEP_INTERVAL_HOURS", 1),
		ProlongedAfterHours: getInt("PROLONGED_AFTER_HOURS", 24),

		SnapshotRetentionDays:        getInt("SNAPSHOT_RETENTION_DAYS", 7),
		SnapshotCleanupIntervalHours: getInt("SNAPSHOT_CLEANUP_INTERVAL_HOURS", 24),
	}

	lvl := slog.LevelInfo
	if strings.ToLower(cfg.LogLevel) == "debug" {
		lvl = slog.LevelDebug
	}
	slog.SetDefault(slog.New(slog.NewJSONHandler(os.Stdout, &slog.HandlerOptions{Level: lvl})))

	return cfg
}

func getEnv(key, fallback string) string {
	if v, ok := os.LookupEnv(key); ok {
		return v
	}
	return fallback
}

func getInt(key string, fallback int) int {
	if v, ok := os.LookupEnv(key); ok {
		if i, err := strconv.Atoi(v); err == nil {
			return i
		}
	}
	return fallback
}

func getBool(key string, fallback bool) bool {
	if v, ok := os.LookupEnv(key); ok {
		b, err := strconv.ParseBool(v)
		if err == nil {
			return b
		}
	}
	return fallback
}

func getFloat(key string, fallback float64) float64 {
	if v, ok := os.LookupEnv(key); ok {
		if f, err := strconv.ParseFloat(v, 64); err == nil {
			return f
		}
	}
	return fallback
}
