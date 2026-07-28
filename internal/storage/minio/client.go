package minioclient

import (
	"bytes"
	"context"
	"fmt"
	"io"
	"log/slog"
	"time"

	"github.com/minio/minio-go/v7"
	"github.com/minio/minio-go/v7/pkg/credentials"
)

type Client struct {
	mc            *minio.Client
	mcPublic      *minio.Client
	bucketFrames  string
	bucketClips   string
	retentionDays int
}

func NewClient(endpoint, accessKey, secretKey, bucketFrames, bucketClips string, useSSL bool, retentionDays int) (*Client, error) {
	mc, err := minio.New(endpoint, &minio.Options{
		Creds:  credentials.NewStaticV4(accessKey, secretKey, ""),
		Secure: useSSL,
		Region: "us-east-1",
	})
	if err != nil {
		return nil, fmt.Errorf("minio new: %w", err)
	}

	publicEndpoint := endpoint
	if endpoint == "minio:9000" {
		publicEndpoint = "localhost:9000"
	}

	mcPublic, err := minio.New(publicEndpoint, &minio.Options{
		Creds:  credentials.NewStaticV4(accessKey, secretKey, ""),
		Secure: useSSL,
		Region: "us-east-1",
	})
	if err != nil {
		return nil, fmt.Errorf("minio public new: %w", err)
	}

	c := &Client{
		mc:            mc,
		mcPublic:      mcPublic,
		bucketFrames:  bucketFrames,
		bucketClips:   bucketClips,
		retentionDays: retentionDays,
	}
	if err := c.ensureBuckets(context.Background()); err != nil {
		return nil, err
	}
	return c, nil
}

func (c *Client) ensureBuckets(ctx context.Context) error {
	for _, b := range []string{c.bucketFrames, c.bucketClips} {
		exists, err := c.mc.BucketExists(ctx, b)
		if err != nil {
			return fmt.Errorf("check bucket %q: %w", b, err)
		}
		if !exists {
			if err := c.mc.MakeBucket(ctx, b, minio.MakeBucketOptions{}); err != nil {
				return fmt.Errorf("make bucket %q: %w", b, err)
			}
			slog.Info("MinIO bucket created", "bucket", b)
		}
	}
	return nil
}

// UploadFrame stores a raw JPEG frame and returns the object path.
func (c *Client) UploadFrame(ctx context.Context, cameraID string, sessionID string, seq int64, data []byte) (string, error) {
	path := fmt.Sprintf("cameras/%s/%s/%s/%d.jpg", cameraID,
		time.Now().UTC().Format("2006/01/02"), sessionID, seq)

	_, err := c.mc.PutObject(ctx, c.bucketFrames, path,
		bytes.NewReader(data), int64(len(data)),
		minio.PutObjectOptions{ContentType: "image/jpeg"})
	if err != nil {
		return "", fmt.Errorf("upload frame: %w", err)
	}
	return fmt.Sprintf("s3://%s/%s", c.bucketFrames, path), nil
}

// UploadClip stores a video clip file and returns the object path.
func (c *Client) UploadClip(ctx context.Context, eventID, cameraID string, r io.Reader, size int64) (string, error) {
	path := fmt.Sprintf("clips/%s/%s/%s.mp4", cameraID,
		time.Now().UTC().Format("2006/01/02"), eventID)

	_, err := c.mc.PutObject(ctx, c.bucketClips, path, r, size,
		minio.PutObjectOptions{ContentType: "video/mp4"})
	if err != nil {
		return "", fmt.Errorf("upload clip: %w", err)
	}
	return fmt.Sprintf("s3://%s/%s", c.bucketClips, path), nil
}

// PresignedURL returns a pre-signed download URL (valid 24 h).
func (c *Client) PresignedURL(ctx context.Context, bucket, object string) (string, error) {
	u, err := c.mcPublic.PresignedGetObject(ctx, bucket, object, 24*time.Hour, nil)
	if err != nil {
		return "", fmt.Errorf("presign: %w", err)
	}
	return u.String(), nil
}
