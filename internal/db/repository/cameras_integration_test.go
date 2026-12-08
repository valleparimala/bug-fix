package repository

// Integration tests of the active camera limit (see plate_sessions_integration_test.go for how to run
// them against a throwaway Postgres).

import (
	"context"
	"errors"
	"sync"
	"testing"

	"github.com/google/uuid"
	"github.com/hanyaa/sentinel-ai/internal/models"
)

// limitedRepo starts from a database with no cameras (they are soft-deleted, like
// TestCameraListIsAnEmptyArrayNotNull does) and caps active cameras at `limit`.
func limitedRepo(t *testing.T, limit int) (*CameraRepo, context.Context) {
	t.Helper()
	pool := testPool(t)
	ctx := context.Background()
	if _, err := pool.Exec(ctx, `UPDATE cameras SET deleted_at = now() WHERE deleted_at IS NULL`); err != nil {
		t.Fatal(err)
	}
	return NewCameraRepo(pool).WithActiveLimit(limit), ctx
}

func newCamera(t *testing.T, ctx context.Context, repo *CameraRepo, status string) (uuid.UUID, error) {
	t.Helper()
	cam := models.Camera{Name: "it-lim-" + uuid.NewString()[:8], RTSPURL: "rtsp://x/" + uuid.NewString(), Status: status, FPSTarget: 5}
	err := repo.Create(ctx, &cam)
	return cam.ID, err
}

// NVR discovery registers every channel switched off: any number of them fit, none counts.
func TestInactiveCamerasDoNotCountAgainstTheLimit(t *testing.T) {
	repo, ctx := limitedRepo(t, 2)
	for i := 0; i < 10; i++ {
		if _, err := newCamera(t, ctx, repo, CameraInactive); err != nil {
			t.Fatalf("inactive camera %d refused: %v", i, err)
		}
	}
	if n, err := repo.CountActive(ctx); err != nil || n != 0 {
		t.Fatalf("CountActive = %d, %v; want 0", n, err)
	}
}

func TestSwitchingOnStopsAtTheLimitAndSwitchingOffMakesRoom(t *testing.T) {
	repo, ctx := limitedRepo(t, 2)
	var ids []uuid.UUID
	for i := 0; i < 3; i++ {
		id, err := newCamera(t, ctx, repo, CameraInactive)
		if err != nil {
			t.Fatal(err)
		}
		ids = append(ids, id)
	}
	for _, id := range ids[:2] {
		if err := repo.SetActive(ctx, id, true); err != nil {
			t.Fatalf("switching on within the limit: %v", err)
		}
	}
	if err := repo.SetActive(ctx, ids[2], true); !errors.Is(err, ErrActiveLimit) {
		t.Fatalf("third camera over a limit of 2: err = %v, want ErrActiveLimit", err)
	}
	if got, _ := repo.Get(ctx, ids[2]); got.Status != CameraInactive {
		t.Errorf("a refused camera must stay off, is %q", got.Status)
	}
	if err := repo.SetActive(ctx, ids[0], true); err != nil {
		t.Errorf("switching on a camera that is already on must not count it twice: %v", err)
	}
	if err := repo.SetActive(ctx, ids[0], false); err != nil {
		t.Fatal(err)
	}
	if err := repo.SetActive(ctx, ids[2], true); err != nil {
		t.Errorf("after switching one off there is room: %v", err)
	}
	if _, err := newCamera(t, ctx, repo, CameraActive); !errors.Is(err, ErrActiveLimit) {
		t.Errorf("adding an active camera over the limit: err = %v, want ErrActiveLimit", err)
	}
	if err := repo.SetActive(ctx, uuid.New(), false); !errors.Is(err, ErrCameraNotFound) {
		t.Errorf("unknown camera: err = %v, want ErrCameraNotFound", err)
	}
	if n, _ := repo.CountActive(ctx); n != 2 {
		t.Errorf("CountActive = %d, want 2", n)
	}
}

// Two operators (or a double click) switching on cameras at the same moment must not both get the
// last place.
func TestConcurrentSwitchOnsNeverExceedTheLimit(t *testing.T) {
	repo, ctx := limitedRepo(t, 3)
	const n = 12
	ids := make([]uuid.UUID, n)
	for i := range ids {
		id, err := newCamera(t, ctx, repo, CameraInactive)
		if err != nil {
			t.Fatal(err)
		}
		ids[i] = id
	}
	var wg sync.WaitGroup
	errs := make([]error, n)
	for i := range ids {
		wg.Add(1)
		go func(i int) {
			defer wg.Done()
			errs[i] = repo.SetActive(ctx, ids[i], true)
		}(i)
	}
	wg.Wait()
	ok := 0
	for i, err := range errs {
		switch {
		case err == nil:
			ok++
		case !errors.Is(err, ErrActiveLimit):
			t.Errorf("camera %d: unexpected error %v", i, err)
		}
	}
	if active, _ := repo.CountActive(ctx); ok != 3 || active != 3 {
		t.Fatalf("%d switch-ons succeeded and %d cameras are active; want exactly 3", ok, active)
	}
}

func TestNoLimitMeansEveryCameraCanBeOn(t *testing.T) {
	repo, ctx := limitedRepo(t, 0)
	for i := 0; i < 8; i++ {
		if _, err := newCamera(t, ctx, repo, CameraActive); err != nil {
			t.Fatalf("camera %d refused without a limit: %v", i, err)
		}
	}
}
