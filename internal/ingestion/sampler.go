package ingestion

// Sampler keeps track of frame sequences and applies a descale ratio.
// Only every Nth frame passes through (5:1 ratio means 1 out of 5 frames).
type Sampler struct {
	ratio int
	count int64
}

func NewSampler(descaleRatio int) *Sampler {
	if descaleRatio < 1 {
		descaleRatio = 1
	}
	return &Sampler{ratio: descaleRatio}
}

// ShouldKeep returns true and increments the sequence counter when
// the current frame should be forwarded to inference.
func (s *Sampler) ShouldKeep() (keep bool, seq int64) {
	s.count++
	if s.count%int64(s.ratio) == 0 {
		return true, s.count
	}
	return false, s.count
}
