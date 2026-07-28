package ingestion

import (
	"context"
	"fmt"
	"log/slog"
	"sync"
	"time"

	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

// SimSource generates synthetic FrameMessages for a configurable number of
// virtual cameras at a fixed frame rate. Use when SIMULATION_MODE=true to
// drive the full pipeline without real RTSP streams.
type SimSource struct {
	cameraCount int
	fps         int
	pub         *rabbitmq.Publisher
}

func NewSimSource(cameraCount, fps int, pub *rabbitmq.Publisher) *SimSource {
	if cameraCount < 1 {
		cameraCount = 1
	}
	if fps < 1 {
		fps = 1
	}
	return &SimSource{cameraCount: cameraCount, fps: fps, pub: pub}
}

// Run spawns one goroutine per simulated camera and blocks until ctx is cancelled.
func (s *SimSource) Run(ctx context.Context) error {
	interval := time.Second / time.Duration(s.fps)

	var wg sync.WaitGroup
	for i := range s.cameraCount {
		camID := fmt.Sprintf("SIM-%02d", i+1)
		wg.Add(1)
		// Stagger camera starts by 50ms each to avoid thundering-herd on RabbitMQ.
		go func(id string, delay time.Duration) {
			defer wg.Done()
			select {
			case <-time.After(delay):
			case <-ctx.Done():
				return
			}
			s.runCamera(ctx, id, interval)
		}(camID, time.Duration(i)*50*time.Millisecond)
	}

	slog.Info("sim source started", "cameras", s.cameraCount, "fps", s.fps)
	wg.Wait()
	return nil
}

func (s *SimSource) runCamera(ctx context.Context, cameraID string, interval time.Duration) {
	ticker := time.NewTicker(interval)
	defer ticker.Stop()

	var seq int64
	slog.Debug("sim camera started", "camera", cameraID)

	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			seq++
			msg := models.FrameMessage{
				CameraID:  cameraID,
				Timestamp: float64(time.Now().UnixMilli()) / 1000.0,
				FrameData: minimalJPEG,
				Width:     640,
				Height:    640,
				FrameSeq:  seq,
			}
			if err := s.pub.Publish(ctx, rabbitmq.RoutingKeyFrames, msg); err != nil {
				if ctx.Err() != nil {
					return
				}
				slog.Warn("sim frame publish failed",
					"camera", cameraID, "seq", seq, "err", err)
			}
		}
	}
}

// minimalJPEG is a valid 1×1 black pixel JPEG used as placeholder frame data.
// SimDetector ignores pixel content; it seeds detections from camera ID and time.
var minimalJPEG = []byte{
	0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01,
	0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43,
	0x00, 0x08, 0x06, 0x06, 0x07, 0x06, 0x05, 0x08, 0x07, 0x07, 0x07, 0x09,
	0x09, 0x08, 0x0A, 0x0C, 0x14, 0x0D, 0x0C, 0x0B, 0x0B, 0x0C, 0x19, 0x12,
	0x13, 0x0F, 0x14, 0x1D, 0x1A, 0x1F, 0x1E, 0x1D, 0x1A, 0x1C, 0x1C, 0x20,
	0x24, 0x2E, 0x27, 0x20, 0x22, 0x2C, 0x23, 0x1C, 0x1C, 0x28, 0x37, 0x29,
	0x2C, 0x30, 0x31, 0x34, 0x34, 0x34, 0x1F, 0x27, 0x39, 0x3D, 0x38, 0x32,
	0x3C, 0x2E, 0x33, 0x34, 0x32, 0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0x01,
	0x00, 0x01, 0x01, 0x01, 0x11, 0x00, 0xFF, 0xC4, 0x00, 0x1F, 0x00, 0x00,
	0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
	0x09, 0x0A, 0x0B, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F,
	0x00, 0xFB, 0xD4, 0xFF, 0xD9,
}
