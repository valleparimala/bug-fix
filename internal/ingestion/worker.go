package ingestion

import (
	"bufio"
	// "bytes"
	"context"
	"fmt"
	"log/slog"
	"os/exec"
	"strings"
	"time"

	"github.com/hanyaa/sentinel-ai/internal/broker/rabbitmq"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

// Worker captures one RTSP stream, applies the descale ratio,
// and publishes sampled frames to RabbitMQ.
type Worker struct {
	cameraID    string
	rtspURL     string
	frameW      int
	frameH      int
	jpegQuality int
	sampler     *Sampler
	pub         *rabbitmq.Publisher
}

func NewWorker(cameraID, rtspURL string, frameW, frameH, jpegQuality, descaleRatio int, pub *rabbitmq.Publisher) *Worker {
	return &Worker{
		cameraID:    cameraID,
		rtspURL:     rtspURL,
		frameW:      frameW,
		frameH:      frameH,
		jpegQuality: jpegQuality,
		sampler:     NewSampler(descaleRatio),
		pub:         pub,
	}
}

// Run streams the RTSP source via ffmpeg, samples frames at the configured
// ratio (5:1 by default = every 5th frame), and publishes JPEG frames to
// the "frames" routing key on the sentinel exchange.
func (w *Worker) Run(ctx context.Context) error {
	for {
		if err := w.stream(ctx); err != nil {
			if ctx.Err() != nil {
				return ctx.Err()
			}
			slog.Error("ingestion stream error, reconnecting",
				"camera", w.cameraID, "err", err)
			select {
			case <-ctx.Done():
				return ctx.Err()
			case <-time.After(5 * time.Second):
			}
		}
	}
}

func (w *Worker) stream(ctx context.Context) error {
	// ffmpeg pipes raw MJPEG frames to stdout.
	// Each frame is preceded by the JPEG SOI marker (0xFF 0xD8).
	args := []string{
		"-loglevel", "error",
	}
	// If it's a live RTSP camera, add the RTSP flag.
	if strings.HasPrefix(w.rtspURL, "rtsp") {
		args = append(args, "-rtsp_transport", "tcp")
	} else {
		args = append(args, "-re", "-stream_loop", "-1")
	}

	// Add the rest of the arguments
	args = append(args,
		// "-re",
		"-i", w.rtspURL, // w.rtspURL will hold our file path for Task 1
		"-an", // CRITICAL: Drop audio track (fixes exit status 234)
		"-sn", // CRITICAL: Drop subtitles
		"-vf", fmt.Sprintf("scale=%d:%d", w.frameW, w.frameH),
		"-q:v", fmt.Sprintf("%d", w.jpegQuality),
		"-f", "mjpeg",
		"pipe:1",
	)
	cmd := exec.CommandContext(ctx, "ffmpeg", args...)
	stdout, err := cmd.StdoutPipe()
	if err != nil {
		return fmt.Errorf("stdout pipe: %w", err)
	}
	if err := cmd.Start(); err != nil {
		return fmt.Errorf("ffmpeg start: %w", err)
	}

	scanner := newMJPEGScanner(stdout)
	for scanner.Scan() {
		frame := scanner.Bytes()
		keep, seq := w.sampler.ShouldKeep()
		msg := models.FrameMessage{
			CameraID:  w.cameraID,
			Timestamp: float64(time.Now().UnixMilli()) / 1000.0,
			FrameData: frame,
			Width:     w.frameW,
			Height:    w.frameH,
			FrameSeq:  seq,
		}
		routingKeyFull := "frames.full." + w.cameraID
		if err := w.pub.Publish(ctx, routingKeyFull, msg); err != nil {
			slog.Warn("full frame publish failed", "camera", w.cameraID, "seq", seq, "err", err)
		}
		if keep {
			routingKeySampled := "frames.sampled." + w.cameraID
			if err := w.pub.Publish(ctx, routingKeySampled, msg); err != nil {
				slog.Warn("sampled frame publish failed", "camera", w.cameraID, "seq", seq, "err", err)
			}
		}
	}

	if err := cmd.Wait(); err != nil && ctx.Err() == nil {
		return fmt.Errorf("ffmpeg exited: %w", err)
	}
	return nil
}

// newMJPEGScanner returns a bufio.Scanner that splits on JPEG SOI markers.
func newMJPEGScanner(r interface{ Read([]byte) (int, error) }) *bufio.Scanner {
	sc := bufio.NewScanner(r)
	sc.Buffer(make([]byte, 4*1024*1024), 4*1024*1024) // 4 MB max frame
	sc.Split(splitMJPEG)
	return sc
}

// splitMJPEG is a bufio.SplitFunc that returns one JPEG frame per token.
func splitMJPEG(data []byte, atEOF bool) (advance int, token []byte, err error) {
	if len(data) < 2 {
		return 0, nil, nil
	}
	// Find the next SOI after offset 2 (skip the current frame's own SOI).
	for i := 2; i < len(data)-1; i++ {
		if data[i] == 0xFF && data[i+1] == 0xD8 {
			return i, data[:i], nil
		}
	}
	if atEOF && len(data) > 0 {
		return len(data), data, nil
	}
	return 0, nil, nil
}
