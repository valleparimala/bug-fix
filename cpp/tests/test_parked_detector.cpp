// Parked vehicles: when a vehicle counts as parked, when it moves again, and how many plate
// attempts it gets while parked. The frame is 1280 x 720 (diagonal ~1469 px): 1% ~ 14.7 px, 3% ~ 44
// px.

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

#include "Config.h"
#include "EventGate.h"
#include "ParkedDetector.h"
#include "VehicleState.h"

using namespace sentinel;
using alpr::ParkedDetector;

namespace {

constexpr int kW = 1280;
constexpr int kH = 720;

core::AppConfig config(std::initializer_list<std::pair<std::string_view, std::string>> env) {
  return core::AppConfig::from_env([env](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    for (const auto& [key, value] : env) {
      if (key == name) return value;
    }
    return std::nullopt;
  });
}

core::AppConfig parked_config() {
  return config({{"PARKED_AFTER_SEC", "20"},
                 {"PARKED_OCR_INTERVAL_SEC", "10"},
                 {"PARKED_OCR_MAX_ATTEMPTS", "6"}});
}

alpr::IntBox car_at(int x) { return {x, 300, x + 200, 450}; }

// Feeds the same vehicle at 5 fps from `from` to `to` seconds, `x(t)` giving its left edge; returns
// the last change seen.
ParkedDetector::Change feed(const ParkedDetector& d, alpr::ParkedState& s, double from, double to,
                            const std::function<int(double)>& x) {
  ParkedDetector::Change last = ParkedDetector::Change::kNone;
  // Integer frame steps: adding 0.2 repeatedly drifts and would miss exact times such as 20.0.
  const auto frames = static_cast<int>(std::lround((to - from) / 0.2));
  for (int i = 0; i <= frames; ++i) {
    const double t = from + 0.2 * i;
    const auto c = d.update(s, car_at(x(t)), kW, kH, t);
    if (c != ParkedDetector::Change::kNone) last = c;
  }
  return last;
}

}  // namespace

TEST(ParkedDetector, IsOffUnlessPARKED_AFTER_SECIsSet) {
  const auto cfg = config({});
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  EXPECT_FALSE(d.enabled());
  EXPECT_EQ(feed(d, s, 0.0, 600.0, [](double) { return 400; }), ParkedDetector::Change::kNone);
  EXPECT_FALSE(s.parked);
  EXPECT_TRUE(d.plate_attempt_due(s, /*plate_locked=*/false, 600.0));
}

TEST(ParkedDetector, AVehicleStandingStillIsParkedAfterTheConfiguredTime) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  EXPECT_EQ(feed(d, s, 0.0, 19.8, [](double) { return 400; }), ParkedDetector::Change::kNone);
  EXPECT_FALSE(s.parked) << "19.8 s < 20 s";
  EXPECT_EQ(feed(d, s, 20.0, 20.0, [](double) { return 400; }), ParkedDetector::Change::kParked);
  EXPECT_TRUE(s.parked);
  EXPECT_DOUBLE_EQ(s.parked_since, 20.0);
}

TEST(ParkedDetector, DetectorJitterDoesNotCountAsMovement) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  int frame = 0;
  // +-8 px every other frame (more than half of 1%): the 1 s average hides it.
  const auto jitter = [&frame](double) { return 400 + ((frame++ % 2 == 0) ? 8 : -8); };
  EXPECT_EQ(feed(d, s, 0.0, 30.0, jitter), ParkedDetector::Change::kParked);
  EXPECT_EQ(feed(d, s, 30.2, 600.0, jitter), ParkedDetector::Change::kNone);
  EXPECT_TRUE(s.parked);
}

TEST(ParkedDetector, ASlowlyCreepingVehicleIsNeverParked) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  // 4 px per second (a queue inching forward): leaves the 1% window every ~4 s.
  EXPECT_EQ(feed(d, s, 0.0, 120.0, [](double t) { return 100 + static_cast<int>(4.0 * t); }),
            ParkedDetector::Change::kNone);
  EXPECT_FALSE(s.parked);
}

TEST(ParkedDetector, SmallShiftsWhileParkedKeepItParkedALargeOneEndsIt) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  ASSERT_EQ(feed(d, s, 0.0, 20.0, [](double) { return 400; }), ParkedDetector::Change::kParked);
  // 25 px (~1.7%): between the two thresholds, e.g. a person walking past shifts the box.
  EXPECT_EQ(feed(d, s, 20.2, 40.0, [](double) { return 425; }), ParkedDetector::Change::kNone);
  EXPECT_TRUE(s.parked);
  s.plate_attempts = 4;
  // 100 px: beyond 3% of the frame (44 px) and 30% of its 250 px box (75 px): it drives off.
  EXPECT_EQ(feed(d, s, 40.2, 42.0, [](double) { return 500; }), ParkedDetector::Change::kMoving);
  EXPECT_FALSE(s.parked);
  EXPECT_EQ(s.plate_attempts, 0) << "a new parking starts a new attempt budget";
}

TEST(ParkedDetector, AParkedUnlockedPlateGetsALimitedNumberOfSpacedAttempts) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  ASSERT_EQ(feed(d, s, 0.0, 20.0, [](double) { return 400; }), ParkedDetector::Change::kParked);
  int attempts = 0;
  for (int frame = 0; frame <= 2900; ++frame) {  // 5 fps from 20 s to 600 s
    const double t = 20.0 + 0.2 * frame;
    if (d.plate_attempt_due(s, /*plate_locked=*/false, t)) {
      ++attempts;
      ++s.plate_attempts;
      s.last_plate_attempt = t;
    }
  }
  EXPECT_EQ(attempts, 6);
  EXPECT_DOUBLE_EQ(s.last_plate_attempt, 70.0) << "10 s apart: 20, 30, ... 70";
  EXPECT_TRUE(d.gave_up(s, false));
  EXPECT_FALSE(d.gave_up(s, true)) << "a locked plate is not a give-up";
}

TEST(ParkedDetector, AParkedVehicleWithALockedPlateGetsNoAttempt) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  EXPECT_TRUE(d.plate_attempt_due(s, /*plate_locked=*/true, 0.0)) << "not parked: normal rules";
  ASSERT_EQ(feed(d, s, 0.0, 20.0, [](double) { return 400; }), ParkedDetector::Change::kParked);
  EXPECT_FALSE(d.plate_attempt_due(s, /*plate_locked=*/true, 21.0));
}

TEST(ParkedDetector, ParkedVehiclesUseTheSlowerKeepAlive) {
  const auto cfg = config({{"PARKED_AFTER_SEC", "20"},
                           {"EVENT_HEARTBEAT_SECONDS", "3"},
                           {"PARKED_HEARTBEAT_SECONDS", "60"}});
  alpr::VehicleState state;
  state.published_initial = true;
  state.last_published = 100.0;
  EXPECT_TRUE(events::should_publish(state, false, 103.5, cfg)) << "moving: every 3 s";
  state.parking.parked = true;
  EXPECT_FALSE(events::should_publish(state, false, 110.0, cfg));
  EXPECT_FALSE(events::should_publish(state, false, 163.0, cfg)) << "59.5 s since the last event";
  EXPECT_TRUE(events::should_publish(state, false, 163.6, cfg));
}

TEST(ParkedDetector, InvalidSettingsAreRejectedAtStartUp) {
  EXPECT_THROW((void)config({{"PARKED_AFTER_SEC", "-1"}}), core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_MAX_MOVE", "0.05"}, {"PARKED_RESUME_MOVE", "0.03"}}),
               core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_MAX_MOVE", "0.03"}, {"PARKED_RESUME_MOVE", "0.03"}}),
               core::ConfigError)
      << "equal thresholds would flicker";
  EXPECT_THROW((void)config({{"PARKED_RESUME_MOVE", "1.5"}}), core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_OCR_MAX_ATTEMPTS", "-1"}}), core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_OCR_INTERVAL_SEC", "-2"}}), core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_HEARTBEAT_SECONDS", "-5"}}), core::ConfigError);
  EXPECT_NO_THROW((void)config({{"PARKED_AFTER_SEC", "0"}, {"PARKED_OCR_MAX_ATTEMPTS", "0"}}));
}

// Real footage: a van parked close to the camera (box ~600 x 400 px) flipped to "moving again"
// 0.65 s after parking, because people and cars passing in front shifted its box by more than 3%
// of the frame. The tolerance is now also a share of the vehicle's own size.
TEST(ParkedDetector, ABigVehicleCloseToTheCameraStaysParkedWhenItsBoxWobbles) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  const auto van = [](int dx) { return alpr::IntBox{300 + dx, 200, 900 + dx, 600}; };  // diag 721
  for (int i = 0; i <= 100; ++i) {
    (void)d.update(s, van(0), kW, kH, 0.2 * i);
  }
  ASSERT_TRUE(s.parked);
  // 2 s with the box 70 px off (a passer-by merges with it): > 3% of the frame, < 30% of the van.
  for (int i = 1; i <= 10; ++i) {
    EXPECT_EQ(d.update(s, van(70), kW, kH, 20.0 + 0.2 * i), ParkedDetector::Change::kNone);
  }
  EXPECT_TRUE(s.parked);
  // It really drives off: 300 px.
  ParkedDetector::Change last = ParkedDetector::Change::kNone;
  for (int i = 1; i <= 10; ++i) {
    const auto c = d.update(s, van(300), kW, kH, 22.0 + 0.2 * i);
    if (c != ParkedDetector::Change::kNone) last = c;
  }
  EXPECT_EQ(last, ParkedDetector::Change::kMoving);
}

// A small vehicle far away: its own size gives tighter tolerances than the frame, so the frame's
// 1% / 3% apply and a 50 px move (3.4%) is "moving again".
TEST(ParkedDetector, ASmallFarVehicleUsesTheFrameTolerances) {
  const auto cfg = parked_config();
  const ParkedDetector d(cfg);
  alpr::ParkedState s;
  const auto car = [](int dx) { return alpr::IntBox{600 + dx, 100, 660 + dx, 140}; };  // diag 72
  for (int i = 0; i <= 100; ++i) {
    (void)d.update(s, car(0), kW, kH, 0.2 * i);
  }
  ASSERT_TRUE(s.parked);
  ParkedDetector::Change last = ParkedDetector::Change::kNone;
  for (int i = 1; i <= 10; ++i) {
    const auto c = d.update(s, car(50), kW, kH, 20.0 + 0.2 * i);
    if (c != ParkedDetector::Change::kNone) last = c;
  }
  EXPECT_EQ(last, ParkedDetector::Change::kMoving);
}

TEST(ParkedDetector, BoxTolerancesAreValidatedLikeTheFrameOnes) {
  EXPECT_THROW((void)config({{"PARKED_MAX_MOVE_BOX", "0.4"}, {"PARKED_RESUME_MOVE_BOX", "0.3"}}),
               core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_RESUME_MOVE_BOX", "1.2"}}), core::ConfigError);
  EXPECT_THROW((void)config({{"PARKED_MAX_MOVE_BOX", "0"}, {"PARKED_RESUME_MOVE_BOX", "0"}}),
               core::ConfigError)
      << "max must be below resume";
  EXPECT_NO_THROW((void)config({{"PARKED_MAX_MOVE_BOX", "0"}, {"PARKED_RESUME_MOVE_BOX", "0.2"}}))
      << "0 = the frame tolerance alone for staying put";
}
