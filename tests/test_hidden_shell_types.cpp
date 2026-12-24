/// Whether an answer reads a shell type that only the other seat has seen.
///
/// `known=p2:0L` says that p2 knows the chamber is live. An observer in p1's
/// chair knows only that p2 looked, and has to write some type down. The solver
/// is built so that the choice does not matter: it returns every shell the
/// advised seat has not seen to the pool, then averages over the ways the
/// shells another seat has seen can have fallen, weighted by the counts. The
/// recorded type is read by neither step. These tests hold it to that, over
/// positions reached by legal play and to the last bit of every value.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/Notation.h"
#include "solver/Solver.h"
#include "tests/random_walk.h"

namespace bsr {
namespace {

constexpr int kAdvised = 0;
constexpr int kOther = 1;

Position parse(const std::string& text) {
  Position position;
  std::string error;
  EXPECT_TRUE(notation::parsePosition(text, &position, &error)) << error << " in: " << text;
  return position;
}

/// Every way of writing `state` that p1 cannot tell apart once p2 has looked at
/// the chamber: one line for each assignment of types to the shells p2 has seen
/// and p1 has not that the counts allow. Empty when p1 has seen the chamber or
/// can work it out from the counts, or when the position holds a flip that
/// `known=` cannot sit beside.
std::vector<std::string> waysToWrite(const GameState& state) {
  const Tube& tube = state.tube;
  if (tube.empty() || tube.chamberInverted || tube.pinnedFlip || tube.knows(kAdvised, 0)) return {};
  GameState blind = state;
  std::vector<int> hidden;
  int live = tube.live;
  int blank = tube.blank;
  for (int i = 0; i < tube.size(); ++i) {
    if (tube.knows(kAdvised, i)) {
      --(tube.truth[i] == Shell::Live ? live : blank);
      continue;
    }
    blind.tube.truth[i] = Shell::Unknown;
    blind.tube.knownBy[i] = 0;
    if (i == 0 || tube.knows(kOther, i)) hidden.push_back(i);
  }
  if (live == 0 || blank == 0) return {};
  std::vector<std::string> lines;
  for (unsigned assignment = 0; assignment < (1u << hidden.size()); ++assignment) {
    GameState written = blind;
    int liveUsed = 0;
    for (std::size_t j = 0; j < hidden.size(); ++j) {
      const bool isLive = ((assignment >> j) & 1u) != 0u;
      liveUsed += isLive ? 1 : 0;
      written.tube.resolve(hidden[j], isLive ? Shell::Live : Shell::Blank, 1u << kOther);
    }
    if (liveUsed > live || static_cast<int>(hidden.size()) - liveUsed > blank) continue;
    lines.push_back(notation::print(written));
  }
  return lines;
}

/// The two answers are the same answer: every number, the order of the moves
/// and the text that goes with them. Exact comparison is intended.
void expectSameAnswer(const SolveResult& a, const SolveResult& b, const std::string& where) {
  EXPECT_EQ(a.refused, b.refused) << where;
  EXPECT_EQ(a.mover, b.mover) << where;
  EXPECT_EQ(a.value, b.value) << where;
  EXPECT_EQ(a.nodes, b.nodes) << where;
  EXPECT_EQ(a.opponentKnownShells, b.opponentKnownShells) << where;
  EXPECT_EQ(a.assumptions, b.assumptions) << where;
  ASSERT_EQ(a.ranked.size(), b.ranked.size()) << where;
  for (std::size_t i = 0; i < a.ranked.size(); ++i) {
    EXPECT_TRUE(a.ranked[i].action == b.ranked[i].action) << where << " at rank " << i;
    EXPECT_EQ(a.ranked[i].value, b.ranked[i].value) << where << " at rank " << i;
    EXPECT_EQ(a.ranked[i].spendsOnly, b.ranked[i].spendsOnly) << where << " at rank " << i;
  }
}

struct Sweep {
  int advisedToMove = 0;
  int otherToMove = 0;
  int lines = 0;
  int manyHidden = 0;  ///< positions with a second shell only p2 has seen
  unsigned itemsHeld = 0;
  unsigned chargesHeld = 0;
};

/// Walk rounds at `charges` until `wanted` positions have p1 to move, and check
/// that every way of writing each of them gets the same answer. Positions with
/// p2 to move are checked on the way.
Sweep sweep(OpponentModel opponent, int charges, int wanted, std::uint32_t seed) {
  const RuleConfig config = RuleConfig::doubleOrNothing(static_cast<std::uint8_t>(charges));
  SolveOptions options;
  options.seat = kAdvised;
  options.reloadBudget = 0;
  options.opponent = opponent;
  Sweep done;
  for (std::uint32_t round = 0; done.advisedToMove < wanted && round < 5000; ++round) {
    RandomWalk walk(config, 2, charges, seed + round, opponent == OpponentModel::Dealer);
    int fromThisRound = 0;
    while (fromThisRound < 3 && done.advisedToMove < wanted && walk.step()) {
      const GameState& state = walk.state();
      if (state.roundOver()) break;
      // One position in three keeps neighbours from filling the sweep. The
      // size limits keep it to a few seconds: a larger tube or hand multiplies
      // the lines of play and adds no other way to read a shell.
      if (walk.below(3) != 0 || state.tube.size() > 7) continue;
      if (state.players[0].itemCount() + state.players[1].itemCount() > 8) continue;
      const std::vector<std::string> lines = waysToWrite(state);
      if (lines.size() < 2) continue;
      const SolveResult first = solve(parse(lines.front()), config, options);
      EXPECT_FALSE(first.refused) << lines.front() << ": " << first.assumptions;
      for (std::size_t i = 1; i < lines.size(); ++i) {
        expectSameAnswer(first, solve(parse(lines[i]), config, options),
                         lines.front() + " against " + lines[i]);
      }
      ++fromThisRound;
      ++(state.current == kAdvised ? done.advisedToMove : done.otherToMove);
      done.lines += static_cast<int>(lines.size());
      if (first.opponentKnownShells > 1) ++done.manyHidden;
      done.chargesHeld |= 1u << state.players[kAdvised].hp;
      for (int seat = 0; seat < 2; ++seat) {
        for (int i = 0; i < kItemCount; ++i) {
          if (state.players[seat].hand.holds(itemAt(i))) done.itemsHeld |= 1u << i;
        }
      }
    }
  }
  ::testing::Test::RecordProperty("advised_to_move", done.advisedToMove);
  ::testing::Test::RecordProperty("other_to_move", done.otherToMove);
  ::testing::Test::RecordProperty("lines", done.lines);
  ::testing::Test::RecordProperty("many_hidden", done.manyHidden);
  return done;
}

/// All nine items a two-seat table deals.
constexpr unsigned kEveryItem = (1u << 9) - 1u;

/// Each case is 100 positions with p1 to move, so each opponent meets 300.
void checkSweep(OpponentModel opponent, int charges, std::uint32_t seed) {
  const Sweep done = sweep(opponent, charges, 100, seed);
  EXPECT_EQ(done.advisedToMove, 100);
  EXPECT_GT(done.otherToMove, 0);
  EXPECT_GT(done.manyHidden, 0);
  EXPECT_EQ(done.itemsHeld, kEveryItem);
  EXPECT_NE(done.chargesHeld & (1u << 1), 0u) << "no position had p1 on its last charge";
  EXPECT_NE(done.chargesHeld & (1u << charges), 0u) << "no position had p1 on full charges";
}

TEST(HiddenShellTypes, NeverReachTheAnswerAgainstTheSolverAtTwoCharges) {
  checkSweep(OpponentModel::Optimal, 2, 21000);
}

TEST(HiddenShellTypes, NeverReachTheAnswerAgainstTheSolverAtThreeCharges) {
  checkSweep(OpponentModel::Optimal, 3, 31000);
}

TEST(HiddenShellTypes, NeverReachTheAnswerAgainstTheSolverAtFourCharges) {
  checkSweep(OpponentModel::Optimal, 4, 41000);
}

TEST(HiddenShellTypes, NeverReachTheAnswerAgainstTheDealerAtTwoCharges) {
  checkSweep(OpponentModel::Dealer, 2, 22000);
}

TEST(HiddenShellTypes, NeverReachTheAnswerAgainstTheDealerAtThreeCharges) {
  checkSweep(OpponentModel::Dealer, 3, 32000);
}

TEST(HiddenShellTypes, NeverReachTheAnswerAgainstTheDealerAtFourCharges) {
  checkSweep(OpponentModel::Dealer, 4, 42000);
}

TEST(HiddenShellTypes, ADealerPartWayThroughItsTurnIsAveragedOverToo) {
  // `dealer=seen` carries the look into the dealer's own turn, and its target
  // follows whichever type each branch draws.
  //   1L2B, both on one charge. Live one time in three: the dealer fires at p1
  //   and p1 is out. Blank: it fires at itself and keeps the turn at 1L1B,
  //   where a fair coin picks its target and p1 lives half the time.
  //   1/3 * 0 + 2/3 * 1/2 = 1/3.
  const RuleConfig config = RuleConfig::doubleOrNothing(1);
  SolveOptions options;
  options.reloadBudget = 0;
  options.opponent = OpponentModel::Dealer;
  const std::string before = "p1=1/1 p2=1/1 tube=1L2B turn=p2 known=p2:0";
  const SolveResult live = solve(parse(before + "L dealer=seen"), config, options);
  const SolveResult blank = solve(parse(before + "B dealer=seen"), config, options);
  expectSameAnswer(live, blank, before);
  EXPECT_NEAR(live.value, 1.0 / 3.0, 1e-12);
}

TEST(HiddenShellTypes, ASawedBarrelInFrontOfADealerThatLookedIsPublic) {
  // The one place where the recorded type matters. The dealer saws after
  // looking only when the chamber is live (DealerIntelligence.gd 181, 203-215),
  // so the saw tells every seat the type: written as live the position is
  // answered with a certain live chamber, and written as blank it is refused
  // because it cannot arise.
  const std::string before = "p1=2/2 p2=2/2 tube=1L1B turn=p2 sawed known=p2:0";
  SolveOptions options;
  options.reloadBudget = 0;
  options.opponent = OpponentModel::Dealer;
  const SolveResult live =
      solve(parse(before + "L dealer=seen"), RuleConfig::doubleOrNothing(2), options);
  EXPECT_FALSE(live.refused);
  EXPECT_EQ(live.opponentKnownShells, 0);
  EXPECT_NEAR(live.value, 0.0, 1e-12);

  Position position;
  std::string error;
  EXPECT_FALSE(notation::parsePosition(before + "B dealer=seen", &position, &error));
  EXPECT_FALSE(error.empty());
}

}  // namespace
}  // namespace bsr
