// Plates whose OCR reads never repeat exactly: the valid plate closest to all reads, and when it is
// clear enough to lock. Settings as in .env.example (state codes checked, BH plates allowed).

#include <gtest/gtest.h>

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

core::AppConfig env_example_config() {
  return core::AppConfig::from_env([](std::string_view name) -> std::optional<std::string> {
    if (name == "RABBITMQ_URL") return std::string("amqp://x");
    if (name == "PLATE_VALIDATE_STATE_CODE") return std::string("true");
    if (name == "PLATE_ALLOW_BH") return std::string("true");
    return std::nullopt;
  });
}

// Lockable as PlateReader decides it: 3 supporting reads, their weight >= 0.8, margin >= 1.0.
bool lockable(const std::optional<PlateConsensus::Choice>& c) {
  return c && c->supporting >= 3 && c->supporting_weight >= 0.8 &&
         (!c->has_runner_up || c->runner_up_cost - c->cost >= 1.0);
}

// Nine reads of AP39HX3636 modelled on the reported car: no string twice, AP39 / HX / 3636 each
// read correctly several times, some reads with an extra, a missing or a look-alike character.
const std::vector<std::pair<std::string, double>> kReportedReads = {
    {"AP39X3636", 0.85},  {"AP39XX3636", 0.82}, {"CAP9HX3636", 0.70},
    {"APA9HK3636", 0.72}, {"AP39HX3B36", 0.60}, {"4P39HX3636", 0.58},
    {"AP3HX3636", 0.50},  {"AP39H3636", 0.52},  {"APS9HX363", 0.45}};

}  // namespace

TEST(PlateConsensus, TheReportedCarWaitsWhileUndecidedThenLocksTheTruePlate) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (std::size_t i = 0; i < 4; ++i) {
    consensus.add(kReportedReads[i].first, kReportedReads[i].second);
  }
  // Two of four reads have no H: AP39X3636 and AP39HX3636 are about equally likely. Waiting is
  // right; a wrong lock is permanent.
  EXPECT_FALSE(lockable(consensus.choose(rules, 2)));

  for (std::size_t i = 4; i < kReportedReads.size(); ++i) {
    consensus.add(kReportedReads[i].first, kReportedReads[i].second);
  }
  const auto choice = consensus.choose(rules, 2);
  ASSERT_TRUE(choice.has_value());
  EXPECT_EQ(choice->plate, "AP39HX3636");
  EXPECT_TRUE(lockable(choice)) << "cost " << choice->cost << " next " << choice->runner_up_cost
                                << " supporting " << choice->supporting;
  EXPECT_EQ(choice->supporting, kReportedReads.size()) << "every read is within 2 edits";
}

TEST(PlateConsensus, ReadsOfTwoDifferentVehiclesNeverMakeALockablePlate) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (const auto& [text, w] : std::vector<std::pair<std::string, double>>{
           {"MH12AB1234", 0.9}, {"MH12A81234", 0.8}, {"KA05MN9876", 0.9}, {"KA05MN9B76", 0.8}}) {
    consensus.add(text, w);
  }
  EXPECT_FALSE(lockable(consensus.choose(rules, 2)));
}

TEST(PlateConsensus, NoiseThatIsNeverAPlateGivesNothing) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (const char* text : {"HELLOWORLD", "ZZZZZZZZ", "QQQQQQQQQ", "XYXYXYXY"}) {
    consensus.add(text, 0.9);
  }
  EXPECT_FALSE(consensus.choose(rules, 2).has_value());
}

TEST(PlateConsensus, KeepsOnlyUsableReadsAndTheMostRecentSixteen) {
  PlateConsensus consensus;
  consensus.add("AP39", 0.9);              // too short
  consensus.add("AP39HX3636AP39HX", 0.9);  // too long
  consensus.add("AP39-X3636", 0.9);        // not cleaned
  consensus.add("AP39HX3636", 0.0);        // no confidence
  EXPECT_EQ(consensus.size(), 0U);
  for (int i = 0; i < 40; ++i) {
    consensus.add("AP39HX3636", 0.9);
  }
  EXPECT_EQ(consensus.size(), alpr::kConsensusReads);
}

TEST(PlateConsensus, ASingleCleanPlateRepeatedIsItsOwnChoice) {
  const auto cfg = env_example_config();
  const alpr::PlateRules rules(cfg);
  PlateConsensus consensus;
  for (int i = 0; i < 3; ++i) {
    consensus.add("MH12AB1234", 0.9);
  }
  const auto choice = consensus.choose(rules, 2);
  ASSERT_TRUE(choice.has_value());
  EXPECT_EQ(choice->plate, "MH12AB1234");
  EXPECT_DOUBLE_EQ(choice->cost, 0.0);
  EXPECT_TRUE(lockable(choice));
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
    consensus.add(text, w);
  }
  EXPECT_GT(consensus.weakest_agreement("AP29BX2586"), 0.5);
  EXPECT_LT(consensus.weakest_agreement("AP28B2586"), 0.5);
  EXPECT_LT(consensus.weakest_agreement("AP29BX2588"), 0.5);
}

TEST(PlateConsensus, TheReportedCarsTruePlateHasStrongAgreement) {
  PlateConsensus consensus;
  for (const auto& [text, w] : kReportedReads) {
    consensus.add(text, w);
  }
  EXPECT_GT(consensus.weakest_agreement("AP39HX3636"), 0.5);
  EXPECT_LT(consensus.weakest_agreement("AP39X3636"), 0.5) << "the H is on most reads";
}
