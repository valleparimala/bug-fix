#include <gtest/gtest.h>

#include "GoldenConfig.h"
#include "GoldenData.h"
#include "PlateStatus.h"
#include "PlateVoter.h"

using namespace sentinel::alpr;
using sentinel::testing::golden_config;

namespace {

std::optional<std::string> opt_string(const nlohmann::json& j) {
  if (j.is_null()) return std::nullopt;
  return j.get<std::string>();
}

void expect_votes(const std::vector<PlateVote>& got, const nlohmann::json& want) {
  ASSERT_EQ(got.size(), want.size());
  for (std::size_t i = 0; i < got.size(); ++i) {
    EXPECT_EQ(got[i].plate, want[i][0].get<std::string>());
    EXPECT_DOUBLE_EQ(got[i].score, want[i][1].get<double>());  // same additions in the same order
    EXPECT_EQ(got[i].count, want[i][2].get<int>());
  }
}

}  // namespace

// Weighted votes, min agreeing reads, relock and the stitch re-verification, replayed against the
// real Python get_smoothed_plate under 8 configurations.
TEST(PlateVoter, MatchesPythonSequences) {
  const auto& variants = sentinel::testing::golden()["voter"];
  ASSERT_EQ(variants.size(), 8U);
  std::size_t locks = 0;
  std::size_t relocks = 0;
  std::size_t splits = 0;
  for (const auto& variant : variants) {
    const auto cfg = golden_config(variant["config"]);
    for (std::size_t s = 0; s < variant["scenarios"].size(); ++s) {
      PlateVoter voter;
      bool has_plate = false;
      const auto& ops = variant["scenarios"][s];
      for (std::size_t k = 0; k < ops.size(); ++k) {
        SCOPED_TRACE("config " + variant["config"].dump() + " scenario " + std::to_string(s) +
                     " op " + std::to_string(k));
        const auto& op = ops[k];
        const std::string kind = op["op"].get<std::string>();
        if (kind == "read") {
          const auto plate = opt_string(op["plate"]);
          const auto out = voter.submit(plate, op["w"].get<double>(), cfg);
          EXPECT_EQ(out.locked, opt_string(op["ret"]));
          if (out.relocked) {
            has_plate = false;
            ++relocks;
          }
        } else if (kind == "published") {
          has_plate = true;
        } else {  // stitch
          if (cfg.stitch_split_on_plate_conflict && voter.locked()) {
            voter.begin_reverify(op["now"].get<double>());
          }
        }
        const auto& after = op["after"];
        EXPECT_EQ(voter.locked(), opt_string(after["locked"]));
        EXPECT_EQ(has_plate, after["has_plate"].get<bool>());
        EXPECT_EQ(voter.needs_reverify(), after["needs_reverify"].get<bool>());
        EXPECT_EQ(voter.split_pending(), after["split_pending"].get<bool>());
        expect_votes(voter.candidates(), after["candidates"]);
        expect_votes(voter.stitch_candidates(), after["stitch"]);
        if (voter.split_pending()) ++splits;
      }
      if (voter.locked()) ++locks;
    }
  }
  EXPECT_GT(locks, 50U);
  EXPECT_GT(relocks, 3U) << "golden set must exercise relocking";
  EXPECT_GT(splits, 50U) << "golden set must exercise the stitch conflict path";
}

TEST(PlateVoter, LockIsPermanentByDefault) {
  const auto cfg = golden_config(nlohmann::json::object());
  PlateVoter voter;
  EXPECT_FALSE(voter.submit("KA01AB1234", 0.9, cfg).locked);
  EXPECT_FALSE(voter.submit("KA01AB1234", 0.9, cfg).locked);
  const auto locked = voter.submit("KA01AB1234", 0.9, cfg).locked;  // 2.7 >= 2.0
  ASSERT_TRUE(locked.has_value());
  EXPECT_EQ(*locked, "KA01AB1234");
  // A stronger rival afterwards must not displace it.
  const auto after = voter.submit("MH12DE1432", 1.0, cfg);
  EXPECT_EQ(after.locked, locked);
  EXPECT_FALSE(after.relocked);
}

TEST(PlateVoter, NoReadStillRunsTheLockCheck) {
  const auto cfg = golden_config(nlohmann::json::object());
  PlateVoter voter;
  EXPECT_FALSE(voter.submit(std::nullopt, 0.0, cfg).locked);
  EXPECT_FALSE(voter.locked());
}

// The settings of .env.example: a lock needs the same plate twice, not one confident read.
TEST(PlateVoter, TwoAgreeingReadsAreNeededWhenConfigured) {
  const auto cfg = golden_config({{"plate_lock_score", 0.8}, {"plate_min_agreeing_reads", 2}});
  PlateVoter voter;
  EXPECT_FALSE(voter.submit("AP33KF7999", 0.95, cfg).locked) << "one read is not enough";
  EXPECT_FALSE(voter.submit("AP33KF7998", 0.95, cfg).locked) << "a different plate does not agree";
  const auto out = voter.submit("AP33KF7999", 0.6, cfg);
  ASSERT_TRUE(out.locked);
  EXPECT_EQ(*out.locked, "AP33KF7999");
}

TEST(PlateVoter, TwoAgreeingWeakReadsStillNeedTheLockScore) {
  const auto cfg = golden_config({{"plate_lock_score", 0.8}, {"plate_min_agreeing_reads", 2}});
  PlateVoter voter;
  EXPECT_FALSE(voter.submit("AP33KF7999", 0.3, cfg).locked);
  EXPECT_FALSE(voter.submit("AP33KF7999", 0.3, cfg).locked) << "0.6 < 0.8";
  EXPECT_TRUE(voter.submit("AP33KF7999", 0.3, cfg).locked);
}

// The status words the logs use: nothing yet, collecting reads, locked, re-checking after a stitch.
TEST(PlateStatus, FollowsTheVoteFromNoReadToLockedAndReverify) {
  const auto cfg = golden_config({{"plate_lock_score", 0.8}, {"plate_min_agreeing_reads", 2}});
  PlateVoter voter;
  EXPECT_EQ(plate_status(voter), PlateStatus::kNone);
  EXPECT_EQ(leading_vote(voter), nullptr);
  (void)voter.submit(std::nullopt, 0.0, cfg);
  EXPECT_EQ(plate_status(voter), PlateStatus::kNone) << "a rejected read is not a vote";

  (void)voter.submit("AP33KF7999", 0.95, cfg);
  EXPECT_EQ(plate_status(voter), PlateStatus::kVoting);
  ASSERT_NE(leading_vote(voter), nullptr);
  EXPECT_EQ(leading_vote(voter)->plate, "AP33KF7999");

  (void)voter.submit("AP33KF7999", 0.6, cfg);
  EXPECT_EQ(plate_status(voter), PlateStatus::kLocked);

  voter.begin_reverify(10.0);
  EXPECT_EQ(plate_status(voter), PlateStatus::kReverify);
  EXPECT_EQ(plate_status_name(PlateStatus::kNone), "none");
  EXPECT_EQ(plate_status_name(PlateStatus::kVoting), "voting");
  EXPECT_EQ(plate_status_name(PlateStatus::kLocked), "locked");
  EXPECT_EQ(plate_status_name(PlateStatus::kReverify), "reverify");
}

TEST(PlateStatus, TheLeaderIsTheHighestScoreAndTheFirstOnATie) {
  const auto cfg = golden_config({{"plate_lock_score", 10.0}});
  PlateVoter voter;
  (void)voter.submit("AP33KF7999", 0.5, cfg);
  (void)voter.submit("AP33KF7998", 0.5, cfg);
  EXPECT_EQ(leading_vote(voter)->plate, "AP33KF7999") << "tie: the first candidate leads";
  (void)voter.submit("AP33KF7998", 0.1, cfg);
  EXPECT_EQ(leading_vote(voter)->plate, "AP33KF7998");
}
