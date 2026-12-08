#include <gtest/gtest.h>

#include <map>
#include <memory>

#include "ByteTrack.h"
#include "GoldenData.h"

using sentinel::vision::ByteTrack;
using sentinel::vision::ByteTrackParams;
using sentinel::vision::Detection;
using sentinel::vision::TrackIdSource;

namespace {

// The worker's tracker settings (CONF_VEHICLE=0.5, buffer 90, matching 0.4, 5 fps).
ByteTrackParams worker_params() {
  ByteTrackParams p;
  p.track_activation_threshold = 0.5;
  p.lost_track_buffer = 90;
  p.minimum_matching_threshold = 0.4;
  p.frame_rate = 5;
  return p;
}

std::vector<Detection> to_detections(const nlohmann::json& dets) {
  std::vector<Detection> out;
  for (const auto& d : dets) {
    out.push_back({{d[0], d[1], d[2], d[3]}, d[4].get<double>(), d[5].get<int>()});
  }
  return out;
}

}  // namespace

// Track ids are labels. Python assigns them in set-iteration order, C++ in detection order, so
// the contract tested here is the stronger one: every frame groups the same detections into the
// same tracks, i.e. python-id <-> cpp-id is a consistent one-to-one relabelling.
TEST(ByteTrack, MatchesSupervisionOnGoldenScenarios) {
  const auto& scenarios = sentinel::testing::golden()["tracking"];
  ASSERT_GT(scenarios.size(), 20U);

  std::size_t frames_total = 0;
  std::size_t frames_identical_ids = 0;
  std::size_t tracked_detections = 0;

  for (std::size_t sc = 0; sc < scenarios.size(); ++sc) {
    auto ids = std::make_shared<TrackIdSource>();
    std::vector<ByteTrack> trackers;
    for (int c = 0; c < scenarios[sc]["cams"].get<int>(); ++c) {
      trackers.emplace_back(worker_params(), ids);
    }
    std::map<int, int> py_to_cpp;
    std::map<int, int> cpp_to_py;

    for (std::size_t f = 0; f < scenarios[sc]["frames"].size(); ++f) {
      SCOPED_TRACE("scenario " + std::to_string(sc) + " frame " + std::to_string(f));
      const auto& frame = scenarios[sc]["frames"][f];
      const auto got =
          trackers[frame["cam"].get<std::size_t>()].update(to_detections(frame["dets"]));
      const auto& want = frame["out"];

      ASSERT_EQ(got.size(), want.size());
      bool identical = true;
      for (std::size_t k = 0; k < got.size(); ++k) {
        ASSERT_EQ(got[k].detection_index, want[k][0].get<std::size_t>());
        const int py = want[k][1].get<int>();
        const int cpp = got[k].tracker_id;
        if (py != cpp) identical = false;
        const auto a = py_to_cpp.emplace(py, cpp);
        const auto b = cpp_to_py.emplace(cpp, py);
        ASSERT_EQ(a.first->second, cpp) << "python id " << py << " maps to two C++ ids";
        ASSERT_EQ(b.first->second, py) << "C++ id " << cpp << " maps to two python ids";
        ++tracked_detections;
      }
      ++frames_total;
      if (identical) ++frames_identical_ids;
    }
  }
  EXPECT_GT(tracked_detections, 2000U) << "scenarios must produce real tracks";
  RecordProperty("frames_total", static_cast<int>(frames_total));
  RecordProperty("frames_with_identical_ids", static_cast<int>(frames_identical_ids));
  std::cout << "[ INFO ] tracker frames compared: " << frames_total
            << ", ids literally identical in " << frames_identical_ids << "\n";
}

TEST(ByteTrack, ConfirmsTrackAndKeepsIdAcrossFrames) {
  ByteTrack tracker(worker_params());
  std::vector<Detection> frame = {{{100, 100, 200, 180}, 0.9, 1}};
  const auto first = tracker.update(frame);
  ASSERT_EQ(first.size(), 1U);  // frame 1 activates immediately
  for (int i = 0; i < 5; ++i) {
    frame[0].box.x1 += 4;
    frame[0].box.x2 += 4;
    const auto out = tracker.update(frame);
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].tracker_id, first[0].tracker_id);
  }
}

TEST(ByteTrack, PrefersHigherScoreWhenOverlapIsEqual) {
  ByteTrack tracker(worker_params());
  const auto first = tracker.update({{{100, 100, 200, 200}, 0.9, 1}});
  ASSERT_EQ(first.size(), 1U);

  // Both candidates overlap the track equally (IoU 90/110); only the score differs.
  const std::vector<Detection> frame = {{{110, 100, 210, 200}, 0.62, 1},  // index 0, weaker
                                        {{90, 100, 190, 200}, 0.95, 1}};  // index 1, stronger
  const auto out = tracker.update(frame);
  int id_of_stronger = -1;
  for (const auto& t : out) {
    if (t.detection_index == 1) id_of_stronger = t.tracker_id;
  }
  EXPECT_EQ(id_of_stronger, first[0].tracker_id) << "fuse_score must favour the 0.95 detection";
}

TEST(ByteTrack, SeparateObjectsGetSeparateIds) {
  ByteTrack tracker(worker_params());
  const std::vector<Detection> frame = {{{0, 0, 100, 80}, 0.9, 1}, {{400, 300, 520, 400}, 0.8, 1}};
  const auto out = tracker.update(frame);
  ASSERT_EQ(out.size(), 2U);
  EXPECT_NE(out[0].tracker_id, out[1].tracker_id);
}

TEST(ByteTrack, SharedIdSourceKeepsIdsUniqueAcrossCameras) {
  auto ids = std::make_shared<TrackIdSource>();
  ByteTrack cam_a(worker_params(), ids);
  ByteTrack cam_b(worker_params(), ids);
  const std::vector<Detection> frame = {{{0, 0, 100, 80}, 0.9, 1}};
  const auto a = cam_a.update(frame);
  const auto b = cam_b.update(frame);
  ASSERT_EQ(a.size(), 1U);
  ASSERT_EQ(b.size(), 1U);
  EXPECT_NE(a[0].tracker_id, b[0].tracker_id);
}
