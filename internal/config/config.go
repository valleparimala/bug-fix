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
	APIPort               string
	JWTSecret             string
	JWTAccessTokenMinutes int

	// Database
	DatabaseURL string
	DBMaxConns  int
	DBMinConns  int

	// RabbitMQ
	RabbitMQURL                string
	RabbitMQExchange           string
	RabbitMQFramesQueue        string
	RabbitMQEventsAPIQueue     string
	RabbitMQEventsAlertQueue   string
	RabbitMQEventsArchiveQueue string

	// MinIO
	MinIOEndpoint     string
	MinIOAccessKey    string
	MinIOSecretKey    string
	MinIOBucketFrames string
	MinIOBucketClips  string
	MinIOUseSSL       bool

	// Ingestion
	FrameDescaleRatio int
	FrameWidth        int
	FrameHeight       int
	JPEGQuality       int
	IngestionWorkers  int

	// Inference
	BatchSize       int
	InferenceDevice string
	ModelPath       string

	// Alerting
	AlertEmailFrom          string
	AlertSMTPHost           string
	AlertSMTPPort           int
	AlertSMTPUser           string
	AlertSMTPPass           string
	AlertWebhookTimeoutSecs int

	// Archiver
	MinEventFrames     int
	MinArchiveSeverity string

	// Retention
	ClipRetentionDays  int
	FrameRetentionDays int

	// Sweeper
	SweepIntervalHours  int
	ProlongedAfterHours int

	// Snapshot cleanup (retention <= 0 disables it)
	SnapshotRetentionDays        int
	SnapshotCleanupIntervalHours int

	// Simulation — set SIMULATION_MODE=true to run without real cameras or GPU.
	// SimulationMode bool
	// SimCameraCount int
	// SimEventRate float64
	// SimFPS int
}

func Load() *Config {
	_ = godotenv.Load()

	cfg := &Config{
		AppEnv:   getEnv("APP_ENV", "development"),
		LogLevel: getEnv("LOG_LEVEL", "info"),

		APIPort:               getEnv("API_PORT", "8000"),
		JWTSecret:             getEnv("JWT_SECRET", "change-me"),
		JWTAccessTokenMinutes: getInt("JWT_ACCESS_TOKEN_MINUTES", 60),

		DatabaseURL: getEnv("DATABASE_URL", "postgres://sentinel:sentinel_dev_password@localhost:5432/sentinel?sslmode=disable"),
		DBMaxConns:  getInt("DB_MAX_CONNS", 20),
		DBMinConns:  getInt("DB_MIN_CONNS", 2),

		RabbitMQURL:                getEnv("RABBITMQ_URL", "amqp://guest:guest@localhost:5672/"),
		RabbitMQExchange:           getEnv("RABBITMQ_EXCHANGE", "sentinel"),
		RabbitMQFramesQueue:        getEnv("RABBITMQ_FRAMES_QUEUE", "inference.frames"),
		RabbitMQEventsAPIQueue:     getEnv("RABBITMQ_EVENTS_API_QUEUE", "api.events"),
		RabbitMQEventsAlertQueue:   getEnv("RABBITMQ_EVENTS_ALERTING_QUEUE", "alerting.events"),
		RabbitMQEventsArchiveQueue: getEnv("RABBITMQ_EVENTS_ARCHIVER_QUEUE", "archiver.events"),

		MinIOEndpoint:     getEnv("MINIO_ENDPOINT", "localhost:9000"),
		MinIOAccessKey:    getEnv("MINIO_ACCESS_KEY", "sentinel"),
		MinIOSecretKey:    getEnv("MINIO_SECRET_KEY", "sentinel_dev_password"),
		MinIOBucketFrames: getEnv("MINIO_BUCKET_FRAMES", "sentinel-frames"),
		MinIOBucketClips:  getEnv("MINIO_BUCKET_CLIPS", "sentinel-clips"),
		MinIOUseSSL:       getBool("MINIO_USE_SSL", false),

		FrameDescaleRatio: getInt("FRAME_DESCALE_RATIO", 5),
		FrameWidth:        getInt("FRAME_WIDTH", 640),
		FrameHeight:       getInt("FRAME_HEIGHT", 640),
		JPEGQuality:       getInt("JPEG_QUALITY", 3),
		IngestionWorkers:  getInt("INGESTION_WORKERS", 20),

		BatchSize:       getInt("BATCH_SIZE", 32),
		InferenceDevice: getEnv("INFERENCE_DEVICE", "cpu"),
		ModelPath:       getEnv("MODEL_PATH", "/models/yolo11.engine"),

		AlertEmailFrom:          getEnv("ALERT_EMAIL_FROM", ""),
		AlertSMTPHost:           getEnv("ALERT_SMTP_HOST", ""),
		AlertSMTPPort:           getInt("ALERT_SMTP_PORT", 587),
		AlertSMTPUser:           getEnv("ALERT_SMTP_USER", ""),
		AlertSMTPPass:           getEnv("ALERT_SMTP_PASS", ""),
		AlertWebhookTimeoutSecs: getInt("ALERT_WEBHOOK_TIMEOUT_SECONDS", 10),

		MinEventFrames:     getInt("MIN_EVENT_FRAMES", 5),
		MinArchiveSeverity: getEnv("MIN_ARCHIVE_SEVERITY", "warning"),

		ClipRetentionDays:  getInt("CLIP_RETENTION_DAYS", 30),
		FrameRetentionDays: getInt("FRAME_RETENTION_DAYS", 7),

		SweepIntervalHours:  getInt("SWEEP_INTERVAL_HOURS", 1),
		ProlongedAfterHours: getInt("PROLONGED_AFTER_HOURS", 24),

		SnapshotRetentionDays:        getInt("SNAPSHOT_RETENTION_DAYS", 7),
		SnapshotCleanupIntervalHours: getInt("SNAPSHOT_CLEANUP_INTERVAL_HOURS", 24),

		// SimulationMode: getBool("SIMULATION_MODE", false),
		// SimCameraCount: getInt("SIM_CAMERA_COUNT", 16),
		// SimEventRate: getFloat("SIM_EVENT_RATE", 0.15),
		// SimFPS: getInt("SIM_FPS", 1),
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
