#include "ByteTrack.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <utility>

#include "Assignment.h"

namespace sentinel::vision {
namespace {

enum class TrackState : std::uint8_t { kNew, kTracked, kLost, kRemoved };

// --- STrack ---------------------------------------------------------------------------------
// Detection-derived tracks keep their box as float32, like the reference (np.float32 `_tlwh`).
struct STrack {
  std::array<float, 4> raw_tlwh{};
  bool has_state{false};
  KalmanState kf;
  TrackState state{TrackState::kNew};
  bool is_activated{false};
  double score{0.0};
  int tracklet_len{0};
  int external_id{-1};
  int internal_id{0};
  int frame_id{0};
  int start_frame{0};
  int min_consecutive{1};

  STrack(const Box& tlbr, double s, int min_consecutive_frames)
      : raw_tlwh{static_cast<float>(tlbr.x1), static_cast<float>(tlbr.y1),
                 static_cast<float>(tlbr.x2 - tlbr.x1), static_cast<float>(tlbr.y2 - tlbr.y1)},
        score(s),
        min_consecutive(min_consecutive_frames) {}

  [[nodiscard]] std::array<double, 4> tlwh() const {
    if (!has_state) {
      return {static_cast<double>(raw_tlwh[0]), static_cast<double>(raw_tlwh[1]),
              static_cast<double>(raw_tlwh[2]), static_cast<double>(raw_tlwh[3])};
    }
    std::array<double, 4> r = {kf.mean[0], kf.mean[1], kf.mean[2], kf.mean[3]};
    r[2] *= r[3];
    r[0] -= r[2] / 2;
    r[1] -= r[3] / 2;
    return r;
  }

  [[nodiscard]] Box tlbr() const {
    if (!has_state) {  // float32 arithmetic, as numpy does on the float32 array
      const float x2 = raw_tlwh[2] + raw_tlwh[0];
      const float y2 = raw_tlwh[3] + raw_tlwh[1];
      return {static_cast<double>(raw_tlwh[0]), static_cast<double>(raw_tlwh[1]),
              static_cast<double>(x2), static_cast<double>(y2)};
    }
    const auto t = tlwh();
    return {t[0], t[1], t[2] + t[0], t[3] + t[1]};
  }

  // (center x, center y, aspect, height) of this track's current box.
  [[nodiscard]] std::array<double, 4> xyah() const {
    if (!has_state) {  // float32 path
      float x = raw_tlwh[0];
      float y = raw_tlwh[1];
      float a = raw_tlwh[2];
      const float h = raw_tlwh[3];
      x += a / 2;
      y += h / 2;
      a /= h;
      return {static_cast<double>(x), static_cast<double>(y), static_cast<double>(a),
              static_cast<double>(h)};
    }
    auto t = tlwh();
    t[0] += t[2] / 2;
    t[1] += t[3] / 2;
    t[2] /= t[3];
    return t;
  }

  void activate(const KalmanFilter& kalman, int frame, TrackIdSource& ids) {
    internal_id = ids.next_internal();
    kf = kalman.initiate(xyah());
    has_state = true;
    tracklet_len = 0;
    state = TrackState::kTracked;
    if (frame == 1) {
      is_activated = true;
    }
    if (min_consecutive == 1) {
      external_id = ids.next_external();
    }
    frame_id = frame;
    start_frame = frame;
  }

  void re_activate(const KalmanFilter& kalman, const STrack& fresh, int frame) {
    kalman.update(kf, fresh.xyah());
    tracklet_len = 0;
    state = TrackState::kTracked;
    frame_id = frame;
    score = fresh.score;
  }

  void update(const KalmanFilter& kalman, const STrack& fresh, int frame, TrackIdSource& ids) {
    frame_id = frame;
    tracklet_len += 1;
    kalman.update(kf, fresh.xyah());
    state = TrackState::kTracked;
    if (tracklet_len == min_consecutive) {
      is_activated = true;
      if (external_id == -1) {
        external_id = ids.next_external();
      }
    }
    score = fresh.score;
  }
};

using TrackPtr = std::shared_ptr<STrack>;
using TrackList = std::vector<TrackPtr>;

// --- matching helpers ------------------------------------------------------------------------
Matrix iou_distance(const TrackList& a, const TrackList& b) {
  Matrix cost(a.size(), b.size(), 1.0);
  for (std::size_t i = 0; i < a.size(); ++i) {
    const Box ba = a[i]->tlbr();
    for (std::size_t j = 0; j < b.size(); ++j) {
      cost.at(i, j) = 1 - box_iou_np(ba, b[j]->tlbr());
    }
  }
  return cost;
}

void fuse_score(Matrix& cost, const TrackList& detections) {
  if (cost.empty()) {
    return;
  }
  for (std::size_t i = 0; i < cost.rows(); ++i) {
    for (std::size_t j = 0; j < cost.cols(); ++j) {
      const double sim = 1 - cost.at(i, j);
      cost.at(i, j) = 1 - sim * detections[j]->score;
    }
  }
}

TrackList joint_tracks(const TrackList& a, const TrackList& b) {
  std::set<int> seen;
  TrackList out;
  for (const TrackList* list : {&a, &b}) {
    for (const TrackPtr& t : *list) {
      if (seen.insert(t->internal_id).second) {
        out.push_back(t);
      }
    }
  }
  return out;
}

// dict semantics: keyed by internal id, first-insertion position, last value wins.
TrackList sub_tracks(const TrackList& a, const TrackList& b) {
  std::vector<int> order;
  std::map<int, TrackPtr> by_id;
  for (const TrackPtr& t : a) {
    if (by_id.find(t->internal_id) == by_id.end()) {
      order.push_back(t->internal_id);
    }
    by_id[t->internal_id] = t;
  }
  for (const TrackPtr& t : b) {
    by_id.erase(t->internal_id);
  }
  TrackList out;
  for (const int id : order) {
    const auto it = by_id.find(id);
    if (it != by_id.end()) {
      out.push_back(it->second);
    }
  }
  return out;
}

std::pair<TrackList, TrackList> remove_duplicate_tracks(const TrackList& a, const TrackList& b) {
  const Matrix dist = iou_distance(a, b);
  std::set<std::size_t> dup_a;
  std::set<std::size_t> dup_b;
  for (std::size_t i = 0; i < dist.rows(); ++i) {
    for (std::size_t j = 0; j < dist.cols(); ++j) {
      if (dist.at(i, j) < 0.15) {
        const int time_a = a[i]->frame_id - a[i]->start_frame;
        const int time_b = b[j]->frame_id - b[j]->start_frame;
        if (time_a > time_b) {
          dup_b.insert(j);
        } else {
          dup_a.insert(i);
        }
      }
    }
  }
  TrackList ra;
  TrackList rb;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (dup_a.count(i) == 0) {
      ra.push_back(a[i]);
    }
  }
  for (std::size_t j = 0; j < b.size(); ++j) {
    if (dup_b.count(j) == 0) {
      rb.push_back(b[j]);
    }
  }
  return {ra, rb};
}

void multi_predict(const KalmanFilter& kalman, const TrackList& tracks) {
  for (const TrackPtr& t : tracks) {
    if (t->state != TrackState::kTracked) {
      t->kf.mean[7] = 0;
    }
    kalman.predict(t->kf);
  }
}

}  // namespace

// --- ByteTrack --------------------------------------------------------------------------------
struct ByteTrack::Impl {
  ByteTrackParams params;
  std::shared_ptr<TrackIdSource> ids;
  KalmanFilter kalman;
  int frame_id{0};
  double det_thresh{0.0};
  int max_time_lost{0};
  TrackList tracked;
  TrackList lost;
  TrackList removed;

  std::vector<TrackPtr> update_tracks(const std::vector<Detection>& all);
};

ByteTrack::ByteTrack(ByteTrackParams params, std::shared_ptr<TrackIdSource> ids)
    : impl_(std::make_unique<Impl>()) {
  impl_->params = params;
  impl_->ids = std::move(ids);
  impl_->det_thresh = params.track_activation_threshold + 0.1;
  impl_->max_time_lost = static_cast<int>(params.frame_rate / 30.0 * params.lost_track_buffer);
}

ByteTrack::~ByteTrack() = default;
ByteTrack::ByteTrack(ByteTrack&&) noexcept = default;
ByteTrack& ByteTrack::operator=(ByteTrack&&) noexcept = default;

void ByteTrack::reset() {
  impl_->frame_id = 0;
  impl_->tracked.clear();
  impl_->lost.clear();
  impl_->removed.clear();
}

TrackList ByteTrack::Impl::update_tracks(const std::vector<Detection>& all) {
  frame_id += 1;
  TrackList activated;
  TrackList refind;
  TrackList lost_now;
  TrackList removed_now;

  const double thr = params.track_activation_threshold;
  TrackList detections;         // high score
  TrackList detections_second;  // 0.1 < score < thr
  for (const Detection& d : all) {
    if (d.conf > thr) {
      detections.push_back(
          std::make_shared<STrack>(d.box, d.conf, params.minimum_consecutive_frames));
    } else if (d.conf > 0.1 && d.conf < thr) {
      detections_second.push_back(
          std::make_shared<STrack>(d.box, d.conf, params.minimum_consecutive_frames));
    }
  }

  TrackList unconfirmed;
  TrackList tracked_confirmed;
  for (const TrackPtr& t : tracked) {
    (t->is_activated ? tracked_confirmed : unconfirmed).push_back(t);
  }

  // Step 2: first association with high-score detections.
  TrackList pool = joint_tracks(tracked_confirmed, lost);
  multi_predict(kalman, pool);
  Matrix dists = iou_distance(pool, detections);
  fuse_score(dists, detections);
  const AssignmentResult first = linear_assignment(dists, params.minimum_matching_threshold);

  for (const auto& [itracked, idet] : first.matches) {
    const TrackPtr& track = pool[itracked];
    const TrackPtr& det = detections[idet];
    if (track->state == TrackState::kTracked) {
      track->update(kalman, *det, frame_id, *ids);
      activated.push_back(track);
    } else {
      track->re_activate(kalman, *det, frame_id);
      refind.push_back(track);
    }
  }

  // Step 3: second association with low-score detections.
  TrackList r_tracked;
  for (const std::size_t i : first.unmatched_rows) {
    if (pool[i]->state == TrackState::kTracked) {
      r_tracked.push_back(pool[i]);
    }
  }
  const Matrix dists2 = iou_distance(r_tracked, detections_second);
  const AssignmentResult second = linear_assignment(dists2, 0.5);
  for (const auto& [itracked, idet] : second.matches) {
    const TrackPtr& track = r_tracked[itracked];
    const TrackPtr& det = detections_second[idet];
    if (track->state == TrackState::kTracked) {
      track->update(kalman, *det, frame_id, *ids);
      activated.push_back(track);
    } else {
      track->re_activate(kalman, *det, frame_id);
      refind.push_back(track);
    }
  }
  for (const std::size_t it : second.unmatched_rows) {
    const TrackPtr& track = r_tracked[it];
    if (track->state != TrackState::kLost) {
      track->state = TrackState::kLost;
      lost_now.push_back(track);
    }
  }

  // Unconfirmed tracks (usually only one frame old) against the still-unmatched detections.
  TrackList remaining;
  for (const std::size_t i : first.unmatched_cols) {
    remaining.push_back(detections[i]);
  }
  Matrix dists3 = iou_distance(unconfirmed, remaining);
  fuse_score(dists3, remaining);
  const AssignmentResult third = linear_assignment(dists3, 0.7);
  for (const auto& [itracked, idet] : third.matches) {
    unconfirmed[itracked]->update(kalman, *remaining[idet], frame_id, *ids);
    activated.push_back(unconfirmed[itracked]);
  }
  for (const std::size_t it : third.unmatched_rows) {
    unconfirmed[it]->state = TrackState::kRemoved;
    removed_now.push_back(unconfirmed[it]);
  }

  // Step 4: start new tracks from confident leftover detections.
  for (const std::size_t inew : third.unmatched_cols) {
    const TrackPtr& track = remaining[inew];
    if (track->score < det_thresh) {
      continue;
    }
    track->activate(kalman, frame_id, *ids);
    activated.push_back(track);
  }

  // Step 5: update state.
  for (const TrackPtr& track : lost) {
    if (frame_id - track->frame_id > max_time_lost) {
      track->state = TrackState::kRemoved;
      removed_now.push_back(track);
    }
  }
  TrackList still_tracked;
  for (const TrackPtr& t : tracked) {
    if (t->state == TrackState::kTracked) {
      still_tracked.push_back(t);
    }
  }
  tracked = joint_tracks(still_tracked, activated);
  tracked = joint_tracks(tracked, refind);
  lost = sub_tracks(lost, tracked);
  lost.insert(lost.end(), lost_now.begin(), lost_now.end());
  lost = sub_tracks(lost, removed);
  removed = removed_now;
  std::tie(tracked, lost) = remove_duplicate_tracks(tracked, lost);

  TrackList output;
  for (const TrackPtr& t : tracked) {
    if (t->is_activated) {
      output.push_back(t);
    }
  }
  return output;
}

std::vector<TrackedDetection> ByteTrack::update(const std::vector<Detection>& detections) {
  const TrackList tracks = impl_->update_tracks(detections);
  std::vector<TrackedDetection> out;
  if (tracks.empty()) {
    return out;
  }

  Matrix cost(detections.size(), tracks.size(), 1.0);
  for (std::size_t i = 0; i < detections.size(); ++i) {
    for (std::size_t j = 0; j < tracks.size(); ++j) {
      cost.at(i, j) = 1 - box_iou_np(detections[i].box, tracks[j]->tlbr());
    }
  }
  const AssignmentResult m = linear_assignment(cost, 0.5);
  std::vector<int> tracker_id(detections.size(), -1);
  for (const auto& [i_det, i_track] : m.matches) {
    tracker_id[i_det] = tracks[i_track]->external_id;
  }
  for (std::size_t i = 0; i < detections.size(); ++i) {
    if (tracker_id[i] != -1) {
      out.push_back({i, tracker_id[i]});
    }
  }
  return out;
}

}  // namespace sentinel::vision
