/// Defects still open: places where the engine or the solver departs from a rule
/// the documents state. Each test holds the behaviour the document asks for, so
/// it fails until the defect is fixed, and is disabled until then. Run them with
/// --gtest_also_run_disabled_tests.

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>

#include "engine/Notation.h"
#include "engine/Rules.h"
#include "engine/Table.h"
#include "solver/Solver.h"

namespace bsr {
namespace {

Position parse(const std::string& text) {
  Position position;
  std::string error;
  EXPECT_TRUE(notation::parsePosition(text, &position, &error)) << error << " in: " << text;
  return position;
}

bool accepts(const std::string& text) {
  Position position;
  std::string error;
  return notation::parsePosition(text, &position, &error);
}

SolveOptions options(OpponentModel opponent, int reloads) {
  SolveOptions out;
  out.seat = 0;
  out.opponent = opponent;
  out.reloadBudget = reloads;
  return out;
}

SolveResult solveText(const std::string& text, const RuleConfig& config, OpponentModel opponent,
                      int reloads) {
  return solve(parse(text), config, options(opponent, reloads));
}

Table tableFrom(const Position& position, const TableOptions& options) {
  Table table(options);
  std::string error;
  EXPECT_TRUE(Table::fromPosition(position, options, &table, &error)) << error;
  return table;
}

/// Open: every multiplayer seat uses the player's phone (docs/RULES.md, "Items", Burner Phone).
TEST(OpenDefects, DISABLED_TheSecondOfTwoMultiplayerSeatsUsesThePlayersPhone) {
  // With eight shells a pick of the eighth becomes the seventh.
  std::map<int, double> named;
  for (const Outcome& outcome :
       rules::apply(parse("p1=4/4 p2=4/4[phone] tube=4L4B turn=p2").state,
                    Action::use(Item::BurnerPhone), RuleConfig::multiplayer(2))) {
    for (int at = 0; at < 8; ++at) {
      if (outcome.state.tube.knows(1, at)) named[at] += outcome.probability;
    }
  }
  EXPECT_NEAR(named[6], 2.0 / 7.0, 1e-12);
  EXPECT_NEAR(named[7], 0.0, 1e-12);
}

/// Open: the solver goes on from a written dealer= memory (docs/RULES.md, "The scripted dealer").
TEST(OpenDefects, DISABLED_ADealerThatBelievesTheChamberBlankActsOnIt) {
  // Believing a blank, the dealer shoots itself. The chamber is live half the time, which kills
  // it: 1. Otherwise one live shell is left, the dealer knows it and shoots p1: 0.
  // 1/2 * 1 + 1/2 * 0 = 1/2.
  const SolveResult result =
      solveText("p1=1/4 p2=1/4 tube=1L1B turn=p2 known=p2:0L dealer=believes:B",
                RuleConfig::storyRound(2), OpponentModel::Dealer, 0);
  ASSERT_FALSE(result.refused) << result.assumptions;
  EXPECT_NEAR(result.value, 0.5, 1e-12);
}

/// Open: every restraint comes off before a load is dealt (docs/RULES.md, "Core mechanics").
TEST(OpenDefects, DISABLED_ALoadFreesTheRestrainedSeatThatIsToMove) {
  RuleConfig config = RuleConfig::multiplayer(2, 1);
  config.itemsPerLoad = 0;
  config.itemsPerLoadMax = 0;
  config.loadTable = {{2, 1}};
  // p2 moves first on two live shells and a blank. It shoots p1: live, 2/3, and p1 is out. A
  // blank leaves two live shells and p1 to move, who wins. 1/3 to p1, and p2 shooting itself
  // would be worth 2/3 to p1.
  const std::string position = "p1=1/1 p2=1/1 tube=0L0B turn=p2";
  EXPECT_NEAR(solveText(position, config, OpponentModel::Optimal, 1).value, 1.0 / 3.0, 1e-12);
  EXPECT_NEAR(solveText(position + " cuffed=p2", config, OpponentModel::Optimal, 1).value,
              1.0 / 3.0, 1e-12)
      << "the load takes the restraint off before p2 is asked for a move";
}

/// Open: another seat ranks its moves by what it can see (docs/RULES.md, "What is not modelled").
TEST(OpenDefects, DISABLED_AnUnheardPhoneDoesNotShowTheOtherSeatWhatOnlyWeSaw) {
  // p2 heard shell 2, 3 or 4, a third each, and has not seen that p1 knows shell 2 is live.
  // What each move is worth to p1 from what p2 knows, by tools/oracle/oracle.py:
  //   p2 heard          shoot self   use Cigarettes   shoot p1
  //   shell 2, live     0.4          0.4              0.6
  //   shell 3, blank    0.55         0.4667           0.5
  //   shell 4, blank    0.55         0.4667           0.5
  // The Cigarettes are never behind another move and lead outright in two of the three.
  const SolveResult result =
      solveText("p1=3/4 p2=2/4[cig] tube=1L3B turn=p2 known=p1:1L phoned=p2@4",
                RuleConfig::doubleOrNothing(4), OpponentModel::Optimal, 0);
  ASSERT_EQ(result.mover, 1);
  ASSERT_FALSE(result.ranked.empty());
  EXPECT_EQ(result.ranked.front().action.describe(result.mover), "use Cigarettes");
}

/// Open: a seat picks evenly between moves that look alike (docs/RULES.md, "What is not modelled").
TEST(OpenDefects, DISABLED_MovesTheOtherSeatCannotTellApartAreATie) {
  // p2 sees one live shell and one blank and no more. Shooting p1 wins on a live chamber and
  // loses to the live shell behind a blank one. Shooting itself is the reverse. Each is 1/2.
  const SolveResult result = solveText("p1=1/1 p2=1/1 tube=1L1B turn=p2 known=p1:0L",
                                       RuleConfig::doubleOrNothing(1), OpponentModel::Optimal, 0);
  ASSERT_EQ(result.ranked.size(), 2u);
  EXPECT_TRUE(result.hasTie());
  EXPECT_EQ(result.bestActions().size(), 2u);
}

/// Open: entry 9 applies only with no dealer= memory (docs/RULES.md, "Approximations").
TEST(OpenDefects, DISABLED_AWrittenDealerMemoryIsNotCalledTheStartOfItsTurn) {
  const SolveResult result = solveText("p1=1/4 p2=1/4 tube=1L2B turn=p2 known=p2:0L dealer=seen",
                                       RuleConfig::storyRound(2), OpponentModel::Dealer, 0);
  ASSERT_FALSE(result.refused) << result.assumptions;
  EXPECT_EQ(result.assumptions.find("start of its turn"), std::string::npos) << result.assumptions;
}

/// Open: a story dealer acts on a chamber it has seen (docs/RULES.md, "The scripted dealer").
TEST(OpenDefects, DISABLED_AStoryDealerThatHasSeenTheChamberIsNotSaidToIgnoreIt) {
  const std::string position = "p1=1/4 p2=1/4 tube=1L2B turn=p2";
  const RuleConfig config = RuleConfig::storyRound(2);
  // Unseen, a fair coin. At itself: 1/3 live wins, 2/3 blank leaves 1L1B, worth 1/2: 2/3. At p1:
  // 1/3 live loses, 2/3 blank leaves p1 a 1L1B worth 1/2: 1/3. The mean is 1/2.
  EXPECT_NEAR(solveText(position, config, OpponentModel::Dealer, 0).value, 0.5, 1e-12);
  // Seen: 1/3 live is fired at p1 and loses. 2/3 blank is fired at itself and leaves 1L1B, worth
  // 1/2. 2/3 * 1/2 = 1/3, so what the dealer has seen does change the answer.
  const SolveResult seen =
      solveText(position + " known=p2:0L dealer=seen", config, OpponentModel::Dealer, 0);
  EXPECT_NEAR(seen.value, 1.0 / 3.0, 1e-12);
  EXPECT_EQ(seen.assumptions.find("does not change the answer"), std::string::npos)
      << seen.assumptions;
}

/// Open: two unseen shells of two types tell the dealer nothing (docs/RULES.md, "The scripted
/// dealer").
TEST(OpenDefects, DISABLED_ADealerThatWorkedNothingOutIsNotLoggedAsKnowingTheChamber) {
  TableOptions options;
  options.config = RuleConfig::doubleOrNothing(2);
  // Two blanks with the chamber flipped are one live shell and one blank. The dealer has seen
  // neither, so none of the three cases holds.
  Table table = tableFrom(parse("p1=2/2 p2=2/2[cuff] tube=0L2B inverted turn=p2"), options);
  table.dealerPass();
  ASSERT_EQ(table.state().tube.live, 1);
  ASSERT_EQ(table.state().tube.blank, 1);
  ASSERT_FALSE(table.dealerMemory().knows);
  for (const Event& event : table.log()) EXPECT_FALSE(event.deduced) << event.text;
}

/// Open: text outside the grammar is refused (engine/Notation.h, "Grammar" and `parse`).
TEST(OpenDefects, DISABLED_MalformedTokensAreRefused) {
  for (const char* text : {
           "p1=4/4[saw]beer p2=4/4 tube=2L3B turn=p1",          // the beer is dropped
           "p1=4/4[saw p2=4/4 tube=2L3B turn=p1",               // the list never closes
           "p1=4/4 p2=4/4 tube=2L3B5 turn=p1",                  // 2L3B
           "p1=4/4 p2=4/4 tube=2L3Bxyz turn=p1",                // 2L3B
           "p1=4/4 p2=4/4 tube=2L3B turn=p1 sawed=no",          // sawed
           "p1=4/4 p2=4/4 tube=2L3B turn=p1 inverted=no",       // inverted
           "p1=4/4 p2=4/4 tube=2L3B turn=p1 restraintused=no",  // restraint used
           "p1=4/4 p2=4/4 tube=2L3B turn=p1 listcigs=no",       // listed
       }) {
    EXPECT_FALSE(accepts(text)) << text;
  }
}

/// Open: a glass on a chamber already known is never starred (docs/RULES.md, "What a seat may do").
TEST(OpenDefects, DISABLED_AGlassOnAFlippedChamberTheCountsSettleOnlySpendsTheItem) {
  // Both shells are blank and the chamber is flipped, so p1 knows it fires live. Shooting p2
  // leaves 2 charges to 1 and a blank, worth 2/3, and looking first changes nothing.
  const SolveResult result = solveText("p1=2/2[mg] p2=2/2 tube=0L2B inverted turn=p1",
                                       RuleConfig::doubleOrNothing(2), OpponentModel::Optimal, 0);
  ASSERT_EQ(result.ranked.size(), 3u);
  ASSERT_NEAR(result.ranked[0].value, 2.0 / 3.0, 1e-12);
  ASSERT_NEAR(result.ranked[1].value, 2.0 / 3.0, 1e-12);
  EXPECT_EQ(result.ranked[1].action.describe(result.mover), "use Magnifying Glass");
  EXPECT_TRUE(result.ranked[1].spendsOnly);
  EXPECT_EQ(result.bestActions().size(), 1u);
}

/// Open: loads are drawn from loadTable (docs/RULES.md, "Settings"; engine/Config.h).
TEST(OpenDefects, DISABLED_DoubleOrNothingDrawsItsLoadsFromTheTable) {
  TableOptions options;
  options.config = RuleConfig::doubleOrNothing(4);
  options.config.loadTable = {{3, 1}};
  for (std::uint32_t seed = 1; seed <= 8; ++seed) {
    options.seed = seed;
    Table table(options);
    table.load();
    EXPECT_EQ(table.state().tube.live, 3) << "seed " << seed;
    EXPECT_EQ(table.state().tube.blank, 1) << "seed " << seed;
  }
}

/// Open: a seat that did not see a flip keeps the counts before it (docs/RULES.md, "Items",
/// Inverter).
TEST(OpenDefects, DISABLED_AFlipOnATableBuiltFromAViewStaysHiddenFromTheOtherSeat) {
  TableOptions options;
  options.config = RuleConfig::doubleOrNothing(4);
  options.seed = 1;
  Table table = tableFrom(parse("p1=1/4[mg,inv] p2=1/4 tube=1L2B turn=p1"), options);
  table.play(Action::use(Item::MagnifyingGlass));
  table.play(Action::use(Item::Inverter));
  const Position mine = table.view(0);
  ASSERT_TRUE(mine.state.tube.pinnedFlip) << "the view carries the flip";
  // p2 saw one live shell and two blanks loaded, and an Inverter used.
  const Table again = tableFrom(mine, options);
  EXPECT_EQ(again.loadedCounts(), std::make_pair(1, 2));
  const Tube theirs = again.view(1).state.tube;
  EXPECT_EQ(theirs.live, 1);
  EXPECT_EQ(theirs.blank, 2);
  EXPECT_TRUE(theirs.chamberInverted);
}

}  // namespace
}  // namespace bsr
