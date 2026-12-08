// Plates whose OCR reads never repeat exactly: the valid plate closest to all reads, and when it is
// clear enough to lock. Settings as in .env.example (state codes checked, BH plates allowed) with
// the consensus switched on at 5 reads.

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Config.h"
#include "PlateConsensus.h"
#include "PlateText.h"

using namespace sentinel;
using alpr::PlateConsensus;

namespace {

constexpr int kMaxEdits = 2;  // PlateReader::kConsensusMaxEdits

core::AppConfig env_example_config() {
  return core::AppConfig::from_env([](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    if (name == "PLATE_VALIDATE_STATE_CODE") return std::string("true");
    if (name == "PLATE_ALLOW_BH") return std::string("true");
    if (name == "PLATE_MIN_AGREEING_READS") return std::string("2");
    if (name == "PLATE_LOCK_SCORE") return std::string("0.8");
    if (name == "PLATE_CONSENSUS_MIN_READS") return std::string("5");
    if (name == "PLATE_CONSENSUS_MARGIN") return std::string("1.0");
    return std::nullopt;
  });
}

using Reads = std::vector<std::pair<std::string, double>>;

// Feeds the reads as PlateReader does (each marked valid or not by the rules).
void feed(PlateConsensus& consensus, const alpr::PlateRules& rules, const Reads& reads,
          std::size_t from, std::size_t to) {
  for (std::size_t i = from; i < to; ++i) {
    consensus.add(reads[i].first, reads[i].second, rules.resolve(reads[i].first).has_value());
  }
}

// The lock decision PlateReader makes: PLATE_CONSENSUS_MIN_READS valid reads, then
// consensus_lockable on the choice.
std::optional<std::string> locks(const PlateConsensus& consensus, const alpr::PlateRules& rules,
                                 const core::AppConfig& cfg) {
  if (consensus.valid_reads() < static_cast<std::size_t>(cfg.plate_consensus_min_reads)) {
    return std::nullopt;
  }
  const auto choice = consensus.choose(rules, kMaxEdits);
  if (!choice || !alpr::consensus_lockable(*choice, consensus, cfg)) {
    return std::nullopt;
  }
  return choice->plate;
}

// Nine reads of AP39HX3636 modelled on the reported car: no string twice, AP39 / HX / 3636 each
// read correctly several times, some reads with an extra, a missing or a look-alike character.
const Reads kReportedReads = {{"AP39X3636", 0.85},  {"AP39XX3636", 0.82}, {"CAP9HX3636", 0.70},
                              {"APA9HK3636", 0.72}, {"AP39HX3B36", 0.60}, {"4P39HX3636", 0.58},
                              {"AP3HX3636", 0.50},  {"AP39H3636", 0.52},  {"APS9HX363", 0.45}};

// The car2 clip (true plate AP29BX2588), as logged: the OCR read the 9 as 8 and the last 8 as 6 on
// most frames. The earlier rules locked AP28X2586 by consensus (5 of 6 reads within 2 edits, cost
// 8.26 against 10.26); with the consensus off, the exact vote locked the car right in three runs.
const Reads kCar2Reads = {{"AP28BX2588", 0.77}, {"AP28X2586", 0.68}, {"AP2982586", 0.73},
                          {"AP298X258", 0.71},  {"AP29BX258", 0.77}, {"AP2X258", 0.76}};

}  // namespace

TEST(PlateConsensus, TheReportedCarWaitsWhileUndecidedThenLocksTheTruePlate) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  feed(consensus, rules, kReportedReads, 0, 4);
  // Two of four reads have no H: AP39X3636 and AP39HX3636 are about equally likely. Waiting is
  // right; a wrong lock is permanent.
  EXPECT_FALSE(locks(consensus, rules, cfg));

  feed(consensus, rules, kReportedReads, 4, kReportedReads.size());
  const auto choice = consensus.choose(rules, kMaxEdits);
  ASSERT_TRUE(choice.has_value());
  EXPECT_EQ(choice->plate, "AP39HX3636");
  EXPECT_EQ(choice->supporting, kReportedReads.size()) << "every read is within 2 edits";
  EXPECT_GE(choice->near, 2U) << "the plate was nearly read: " << choice->near;
  EXPECT_EQ(locks(consensus, rules, cfg), "AP39HX3636")
      << "cost " << choice->cost << " next " << choice->runner_up_cost << " valid reads "
      << consensus.valid_reads();
}

// Regression (fix measured on the car2 clip): a consistent misread must not lock by consensus. No
// read came within one edit of AP28X2586 except the one that produced it, and only three reads were
// valid plates: the exact vote had not had its chance yet.
TEST(PlateConsensus, AMajorityMisreadNeverLocksByConsensus) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (std::size_t i = 0; i < kCar2Reads.size(); ++i) {
    feed(consensus, rules, kCar2Reads, i, i + 1);
    EXPECT_FALSE(locks(consensus, rules, cfg)) << "after read " << i + 1;
  }
  // Even with the stall gate satisfied by more noisy reads, the near-read rule still holds it.
  for (const char* noise : {"AP2982586", "AP298X258", "AP29BX258", "AP2X258"}) {
    consensus.add(noise, 0.7, rules.resolve(noise).has_value());
  }
  const auto choice = consensus.choose(rules, kMaxEdits);
  ASSERT_TRUE(choice.has_value());
  EXPECT_LT(choice->near, 2U) << choice->plate;
  EXPECT_FALSE(locks(consensus, rules, cfg)) << choice->plate;
}

TEST(PlateConsensus, ReadsOfTwoDifferentVehiclesNeverMakeALockablePlate) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  const Reads reads = {{"MH12AB1234", 0.9}, {"MH12A81234", 0.8}, {"KA05MN9876", 0.9},
                       {"KA05MN9B76", 0.8}, {"MH12AB123", 0.7},  {"KA05MN987", 0.7}};
  feed(consensus, rules, reads, 0, reads.size());
  EXPECT_FALSE(locks(consensus, rules, cfg));
}

// A lone candidate has no runner-up to beat, so every stored read must support it.
TEST(PlateConsensus, ALoneCandidateNeedsEveryReadBehindIt) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  const Reads reads = {{"MH12AB1234", 0.5},
                       {"MH12AB123", 0.5},
                       {"MH12A1234", 0.5},
                       {"MH12AB124", 0.5},
                       {"MH12AB12345", 0.5}};
  feed(consensus, rules, reads, 0, reads.size());
  const auto choice = consensus.choose(rules, kMaxEdits);
  ASSERT_TRUE(choice.has_value());
  EXPECT_EQ(choice->plate, "MH12AB1234");
  EXPECT_EQ(choice->supporting, reads.size());
  EXPECT_EQ(locks(consensus, rules, cfg), "MH12AB1234");

  // The rule itself, on a choice with no runner-up (the reads' alignments usually offer one, so it
  // is built by hand): one stored read not behind the plate is enough to wait.
  PlateConsensus::Choice lone;
  lone.plate = "MH12AB1234";
  lone.has_runner_up = false;
  lone.supporting = reads.size();
  lone.near = 3;
  lone.near_weight = 1.5;
  EXPECT_TRUE(alpr::consensus_lockable(lone, consensus, cfg));
  lone.supporting = reads.size() - 1;
  EXPECT_FALSE(alpr::consensus_lockable(lone, consensus, cfg));
  lone.supporting = reads.size();
  lone.near = 1;  // the plate itself was read once, nothing else came close
  EXPECT_FALSE(alpr::consensus_lockable(lone, consensus, cfg));
}

TEST(PlateConsensus, NoiseThatIsNeverAPlateGivesNothing) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (const char* text : {"HELLOWORLD", "ZZZZZZZZ", "QQQQQQQQQ", "XYXYXYXY"}) {
    consensus.add(text, 0.9, false);
  }
  EXPECT_FALSE(consensus.choose(rules, kMaxEdits).has_value());
}

TEST(PlateConsensus, KeepsOnlyUsableReadsAndTheMostRecentSixteen) {
  PlateConsensus consensus;
  consensus.add("AP39", 0.9, false);              // too short
  consensus.add("AP39HX3636AP39HX", 0.9, false);  // too long
  consensus.add("AP39-X3636", 0.9, false);        // not cleaned
  consensus.add("AP39HX3636", 0.0, true);         // no confidence
  EXPECT_EQ(consensus.size(), 0U);
  for (int i = 0; i < 40; ++i) {
    consensus.add("AP39HX3636", 0.9, i % 2 == 0);
  }
  EXPECT_EQ(consensus.size(), alpr::kConsensusReads);
  EXPECT_EQ(consensus.valid_reads(), alpr::kConsensusReads / 2);
}

TEST(PlateConsensus, ASingleCleanPlateRepeatedIsItsOwnChoice) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (int i = 0; i < 5; ++i) {
    consensus.add("MH12AB1234", 0.9, true);
  }
  const auto choice = consensus.choose(rules, kMaxEdits);
  ASSERT_TRUE(choice.has_value());
  EXPECT_EQ(choice->plate, "MH12AB1234");
  EXPECT_DOUBLE_EQ(choice->cost, 0.0);
  EXPECT_EQ(choice->near, 5U);
  EXPECT_EQ(locks(consensus, rules, cfg), "MH12AB1234");
}

TEST(PlateConsensus, SwitchedOffItNeverLocks) {
  auto cfg = env_example_config();
  cfg.plate_consensus_min_reads = 0;
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  feed(consensus, rules, kReportedReads, 0, kReportedReads.size());
  const auto choice = consensus.choose(rules, kMaxEdits);
  ASSERT_TRUE(choice.has_value());
  EXPECT_FALSE(alpr::consensus_lockable(*choice, consensus, cfg));
}

TEST(PlateConsensus, TheSettingsAreValidated) {
  const auto with = [](const char* reads, const char* margin) {
    return core::AppConfig::from_env([=](std::string_view name) -> std::optional<std::string> {
      if (name == "RABBITMQ_URL") return std::string("amqp://x");
      if (name == "PLATE_CONSENSUS_MIN_READS") return std::string(reads);
      if (name == "PLATE_CONSENSUS_MARGIN") return std::string(margin);
      return std::nullopt;
    });
  };
  EXPECT_NO_THROW((void)with("0", "1.0"));
  EXPECT_NO_THROW((void)with("3", "0"));
  EXPECT_THROW((void)with("1", "1.0"), core::ConfigError) << "one read is not an agreement";
  EXPECT_THROW((void)with("-1", "1.0"), core::ConfigError);
  EXPECT_THROW((void)with("3", "-0.5"), core::ConfigError);
}

// Regression seen on site and in the real-clip check (2026-11-06): the consensus locked typos such
// as AP28B2586 among reads of AP29BX2586. A plate whose characters only some reads show has weak
// agreement; PlateReader requires more than half at every position.
TEST(PlateConsensus, ATypoOnlySomeReadsMadeHasWeakAgreement) {
  PlateConsensus consensus;
  for (const auto& [text, w] : std::vector<std::pair<std::string, double>>{{"AP29BX2586", 0.8},
                                                                           {"AP29BX2586", 0.75},
                                                                           {"AP28B2586", 0.9},
                                                                           {"AP29BX2588", 0.8},
                                                                           {"AP29BX2586", 0.7}}) {
    consensus.add(text, w, true);
  }
  EXPECT_GT(consensus.weakest_agreement("AP29BX2586"), 0.5);
  EXPECT_LT(consensus.weakest_agreement("AP28B2586"), 0.5);
  EXPECT_LT(consensus.weakest_agreement("AP29BX2588"), 0.5);
}

TEST(PlateConsensus, TheReportedCarsTruePlateHasStrongAgreement) {
  PlateConsensus consensus;
  for (const auto& [text, w] : kReportedReads) {
    consensus.add(text, w, true);
  }
  EXPECT_GT(consensus.weakest_agreement("AP39HX3636"), 0.5);
  EXPECT_LT(consensus.weakest_agreement("AP39X3636"), 0.5) << "the H is on most reads";
}
