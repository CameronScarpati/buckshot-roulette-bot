/// Random deals at a reload, and a search that deepens one reload at a time.
/// The deals are checked as a distribution: they sum to one, they spread the
/// count evenly, they stop at the table limit, and two positions given the
/// same seed meet the same deals. The deepening is checked against the plain
/// search at the depth it reports.

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>

#include "engine/Notation.h"
#include "engine/Rules.h"
#include "solver/Solver.h"

namespace bsr {
namespace {

GameState parse(const std::string& text) {
  GameState state;
  std::string error;
  EXPECT_TRUE(notation::parse(text, &state, &error)) << error << " in: " << text;
  return state;
}

/// What a reload dealt `seat` in `after`, given what it held in `before`.
int dealtTo(const GameState& before, const GameState& after, int seat) {
  return after.players[seat].itemCount() - before.players[seat].itemCount();
}

TEST(SampledDeals, ProbabilitiesSumToOne) {
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=4/4 p2=4/4 tube=1L0B turn=p1");
  const std::vector<Outcome> outcomes = rules::sampledReloadOutcomes(state, config, 8, 7);
  double total = 0.0;
  for (const Outcome& outcome : outcomes) total += outcome.probability;
  EXPECT_NEAR(total, 1.0, 1e-12);
  // Seven loads in double or nothing, eight deals each.
  EXPECT_EQ(outcomes.size(), rules::loadDistribution(config).size() * 8);
}

TEST(SampledDeals, CountsSpreadEvenlyOverTheRange) {
  // Double or nothing deals 2 to 5. Eight samples give each count twice, and
  // both seats take the same count in one deal, as the game deals them.
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=4/4 p2=4/4 tube=1L0B turn=p1");
  const std::vector<Outcome> outcomes = rules::sampledReloadOutcomes(state, config, 8, 11);
  std::map<int, int> perCount;
  const std::size_t perLoad = 8;
  for (std::size_t k = 0; k < perLoad; ++k) {
    const GameState& after = outcomes[k].state;
    EXPECT_EQ(dealtTo(state, after, 0), dealtTo(state, after, 1));
    ++perCount[dealtTo(state, after, 0)];
  }
  EXPECT_EQ(perCount.size(), 4u);
  for (const auto& entry : perCount) {
    EXPECT_GE(entry.first, 2);
    EXPECT_LE(entry.first, 5);
    EXPECT_EQ(entry.second, 2) << "count " << entry.first;
  }
}

TEST(SampledDeals, StopAtTheTableLimit) {
  // A seat holding seven items has room for one more, whatever the count.
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  const GameState state =
      parse("p1=4/4[beer,beer,beer,beer,beer,beer,beer] p2=4/4 tube=1L0B turn=p1");
  for (const Outcome& outcome : rules::sampledReloadOutcomes(state, config, 16, 3)) {
    EXPECT_EQ(outcome.state.players[0].itemCount(), 8);
    EXPECT_LE(outcome.state.players[1].itemCount(), 8);
  }

  // A lower limit stops the deal sooner, and a seat out of the round is dealt
  // nothing. Multiplayer deals 2 items a load.
  RuleConfig low = RuleConfig::multiplayer(3, 4);
  low.itemLimit = 3;
  const GameState three = parse("p1=4/4[beer,beer] p2=0/4 p3=4/4 tube=1L0B turn=p1");
  for (const auto& outcomes :
       {rules::sampledReloadOutcomes(three, low, 16, 3), rules::reloadOutcomes(three, low, true)}) {
    ASSERT_FALSE(outcomes.empty());
    for (const Outcome& outcome : outcomes) {
      EXPECT_EQ(outcome.state.players[0].itemCount(), 3);
      EXPECT_EQ(outcome.state.players[1].itemCount(), 0);
      EXPECT_EQ(outcome.state.players[2].itemCount(), 2);
    }
  }
}

TEST(SampledDeals, SameSeedSameDealsInEveryPosition) {
  // Two positions that differ in charges meet the same items, which is what
  // keeps the noise out of a comparison between two moves.
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  const GameState a = parse("p1=4/4 p2=4/4 tube=1L0B turn=p1");
  const GameState b = parse("p1=2/4 p2=3/4 tube=1L0B turn=p1");
  const auto first = rules::sampledReloadOutcomes(a, config, 8, 5);
  const auto second = rules::sampledReloadOutcomes(b, config, 8, 5);
  ASSERT_EQ(first.size(), second.size());
  for (std::size_t i = 0; i < first.size(); ++i) {
    EXPECT_TRUE(first[i].state.players[0].hand == second[i].state.players[0].hand);
    EXPECT_TRUE(first[i].state.players[1].hand == second[i].state.players[1].hand);
    EXPECT_EQ(first[i].probability, second[i].probability);
  }
  // A different seed deals something else somewhere.
  const auto other = rules::sampledReloadOutcomes(a, config, 8, 6);
  bool differs = false;
  for (std::size_t i = 0; i < first.size(); ++i) {
    if (!(first[i].state.players[0].hand == other[i].state.players[0].hand)) differs = true;
  }
  EXPECT_TRUE(differs);
}

TEST(SampledDeals, AnItemHeldChangesOnlyTheDrawsOfItsOwnType) {
  // A seat holds at most one Cigarettes in double or nothing. Two positions
  // apart by the one p1 smoked meet the same deals until p1 is dealt another,
  // and p2's deal never moves.
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  const auto held =
      rules::sampledReloadOutcomes(parse("p1=4/4[cig] p2=4/4 tube=1L0B turn=p1"), config, 32, 5);
  const auto smoked =
      rules::sampledReloadOutcomes(parse("p1=4/4 p2=4/4 tube=1L0B turn=p1"), config, 32, 5);
  ASSERT_EQ(held.size(), smoked.size());
  int same = 0;
  int apart = 0;
  for (std::size_t k = 0; k < 32; ++k) {
    const GameState& with = held[k].state;
    const GameState& without = smoked[k].state;
    EXPECT_TRUE(with.players[1].hand == without.players[1].hand) << "deal " << k;
    const Hand& kept = with.players[0].hand;
    const Hand& dealt = without.players[0].hand;
    ASSERT_EQ(kept.size(), dealt.size() + 1);
    bool met = false;
    for (int i = 0; i < dealt.size() && !met; ++i) {
      const Item item = dealt.at[static_cast<std::size_t>(i)];
      met = item == Item::Cigarettes;
      if (!met) {
        EXPECT_EQ(kept.at[static_cast<std::size_t>(i + 1)], item) << "deal " << k;
      }
    }
    ++(met ? apart : same);
  }
  EXPECT_GT(same, 0);
  EXPECT_GT(apart, 0);
}

TEST(SampledDeals, EveryTypeIsAboutEquallyLikely) {
  // 64 samples of 2 to 5 items for two seats is 448 draws over nine types, so
  // each type expects about 50. A type drawn under 20 or over 90 times would
  // be a broken draw, not bad luck (each bound is more than five standard
  // deviations out).
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=4/4 p2=4/4 tube=1L0B turn=p1");
  const auto outcomes = rules::sampledReloadOutcomes(state, config, 64, 99);
  std::map<int, int> seen;
  for (std::size_t k = 0; k < 64; ++k) {
    for (int seat = 0; seat < 2; ++seat) {
      const Hand& hand = outcomes[k].state.players[seat].hand;
      for (int i = 0; i < hand.size(); ++i) {
        ++seen[static_cast<int>(hand.at[static_cast<std::size_t>(i)])];
      }
    }
  }
  EXPECT_EQ(seen.size(), config.itemPool.size());
  for (const auto& entry : seen) {
    EXPECT_GT(entry.second, 20) << "type " << entry.first;
    EXPECT_LT(entry.second, 90) << "type " << entry.first;
  }
}

TEST(SampledDeals, AnEmptyPoolDealsNothing) {
  const RuleConfig config = RuleConfig::storyRound(1);
  const GameState state = parse("p1=2/2 p2=2/2 tube=1L0B turn=p1");
  for (const Outcome& outcome : rules::sampledReloadOutcomes(state, config, 4, 1)) {
    EXPECT_EQ(outcome.state.players[0].itemCount(), 0);
    EXPECT_EQ(outcome.state.players[1].itemCount(), 0);
  }
}

TEST(Deepening, StopsAtZeroWhenTheLoadDecidesTheRound) {
  // One live shell and both seats on their last charge: whoever is shot dies,
  // so no line reaches a reload and depth 0 is exact.
  SolveOptions options;
  options.opponent = OpponentModel::Dealer;
  options.deepen = true;
  options.reloadBudget = 6;
  const SolveResult result =
      solve(parse("p1=1/4 p2=1/4 tube=1L0B turn=p1"), RuleConfig::doubleOrNothing(4), options);
  EXPECT_EQ(result.reloadsSearched, 0);
  EXPECT_TRUE(result.settled);
  EXPECT_FALSE(result.budgetReached);
  EXPECT_DOUBLE_EQ(result.value, 1.0);
}

TEST(Deepening, AnswersAsThePlainSearchAtTheDepthItReports) {
  const GameState state = parse("p1=2/4[saw,mg] p2=4/4[beer,cuff] tube=2L3B turn=p1");
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  SolveOptions deep;
  deep.opponent = OpponentModel::Dealer;
  deep.deepen = true;
  deep.reloadBudget = 2;
  // With these deals the best move holds from depth 0 to depth 1, well inside
  // the node limit.
  deep.dealSamples = 2;
  const SolveResult deepened = solve(state, config, deep);
  ASSERT_FALSE(deepened.ranked.empty());

  SolveOptions plain = deep;
  plain.deepen = false;
  plain.reloadBudget = deepened.reloadsSearched;
  const SolveResult once = solve(state, config, plain);
  ASSERT_EQ(once.ranked.size(), deepened.ranked.size());
  EXPECT_TRUE(once.ranked.front().action == deepened.ranked.front().action);
  EXPECT_DOUBLE_EQ(once.value, deepened.value);
  // It went past depth 0 only if depth 0 was not exact, and stopped either
  // because the best move held or because it ran out of budget.
  if (deepened.reloadsSearched < deep.reloadBudget) {
    EXPECT_TRUE(deepened.settled);
  }
}

TEST(Deepening, ANodeLimitKeepsTheShallowerAnswer) {
  // A limit far below what one reload needs: depth 0 finishes, depth 1 does
  // not, so depth 0 answers and the result does not claim to be settled.
  const GameState state = parse("p1=2/4[saw,mg] p2=4/4[beer,cuff] tube=2L3B turn=p1");
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  SolveOptions zero;
  zero.opponent = OpponentModel::Dealer;
  zero.reloadBudget = 0;
  const SolveResult shallow = solve(state, config, zero);
  ASSERT_FALSE(shallow.nodeLimitHit);

  SolveOptions deep = zero;
  deep.deepen = true;
  deep.reloadBudget = 3;
  deep.nodeLimit = shallow.nodes + 10;
  const SolveResult result = solve(state, config, deep);
  EXPECT_EQ(result.reloadsSearched, 0);
  EXPECT_FALSE(result.settled);
  EXPECT_DOUBLE_EQ(result.value, shallow.value);
  EXPECT_NE(result.assumptions.find("did not finish within the node limit"), std::string::npos);
}

TEST(Deepening, FixedSpreadIsUnchangedWhenNotAsked) {
  // With neither option set, the search is the one it always was.
  const GameState state = parse("p1=2/4[saw,mg] p2=4/4[beer,cuff] tube=2L3B turn=p1");
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  SolveOptions options;
  options.opponent = OpponentModel::Dealer;
  options.reloadBudget = 1;
  const SolveResult result = solve(state, config, options);
  EXPECT_EQ(result.reloadsSearched, 1);
  EXPECT_FALSE(result.settled);
  EXPECT_NE(result.assumptions.find("one fixed set of items"), std::string::npos);
}

}  // namespace
}  // namespace bsr
