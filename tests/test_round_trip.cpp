/// Positions reached by legal play survive the notation: printed and read back,
/// a state is the state it was, and a printed line read and printed again is
/// the same line.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "engine/Dealer.h"
#include "engine/Notation.h"
#include "engine/Rules.h"
#include "solver/Solver.h"
#include "tests/random_walk.h"

namespace bsr {
namespace {

GameState parse(const std::string& text) {
  GameState state;
  std::string error;
  EXPECT_TRUE(notation::parse(text, &state, &error)) << error << " in: " << text;
  return state;
}

/// How many of the lines a sweep printed carried each token.
using Tokens = std::map<std::string, int>;

void countTokens(const std::string& line, Tokens* tokens) {
  for (const char* token :
       {" sawed", " inverted", " restraintused", " cuffed=", " skipped=", " known=p1", " known=p2",
        " load=5:", " tally=p1", " tally=p2", " dir=ccw", " phoned=", " dealer=", "[", "0/"}) {
    if (line.find(token) != std::string::npos) ++(*tokens)[token];
  }
}

/// `state` through the notation and back, as a state and as a line. A flip of
/// a chamber a seat had already seen has no token, so it is compared apart: see
/// the two tests on it below.
void expectRoundTrip(const GameState& state, Tokens* tokens) {
  const std::string line = notation::print(state);
  countTokens(line, tokens);
  const GameState back = parse(line);
  EXPECT_EQ(notation::print(back), line);
  GameState writable = state;
  writable.tube.pinnedFlip = false;
  EXPECT_TRUE(back == writable) << line;
}

TEST(RoundTrip, EveryPositionOfADoubleOrNothingRoundComesBack) {
  Tokens tokens;
  int positions = 0;
  for (std::uint32_t round = 0; round < 400; ++round) {
    const int charges = 2 + static_cast<int>(round % 3);
    RandomWalk walk(RuleConfig::doubleOrNothing(static_cast<std::uint8_t>(charges)), 2, charges,
                    51000 + round);
    do {
      expectRoundTrip(walk.state(), &tokens);
      ++positions;
    } while (walk.step());
  }
  EXPECT_GT(positions, 4000);
  for (const char* token :
       {" sawed", " inverted", " restraintused", " cuffed=", " skipped=", " known=p1", " known=p2",
        " load=5:", " tally=p1", " tally=p2", "[", "0/"}) {
    EXPECT_GT(tokens[token], 20) << "the sweep barely met" << token;
  }
}

TEST(RoundTrip, EveryPositionOfAStoryRoundComesBack) {
  Tokens tokens;
  for (std::uint32_t round = 0; round < 200; ++round) {
    const RuleConfig config = RuleConfig::storyRound(1 + static_cast<int>(round % 3));
    RandomWalk walk(config, 2, config.charges, 52000 + round);
    do {
      expectRoundTrip(walk.state(), &tokens);
    } while (walk.step());
  }
  EXPECT_GT(tokens[" known=p1"], 20);
  EXPECT_GT(tokens[" sawed"], 20);
}

TEST(RoundTrip, EveryPositionOfAMultiplayerRoundComesBack) {
  Tokens tokens;
  for (std::uint32_t round = 0; round < 200; ++round) {
    const int players = 3 + static_cast<int>(round % 2);
    RandomWalk walk(RuleConfig::multiplayer(static_cast<std::uint8_t>(players), 3), players, 3,
                    53000 + round);
    do {
      expectRoundTrip(walk.state(), &tokens);
    } while (walk.step());
  }
  EXPECT_GT(tokens[" dir=ccw"], 20);
  EXPECT_GT(tokens[" cuffed="], 20);
}

TEST(RoundTrip, AWholePositionKeepsItsPhoneReadsAndTheDealersMemory) {
  // p2 plays the dealer's script, whose passes leave the memories, and reads are
  // added at sizes the load can have held.
  Tokens tokens;
  const RuleConfig config = RuleConfig::doubleOrNothing(4);
  for (std::uint32_t round = 0; round < 400; ++round) {
    RandomWalk walk(config, 2, 4, 54000 + round, true);
    while (walk.step()) {
      Position position;
      position.state = walk.state();
      position.dealerMemory = walk.memory();
      if (position.state.roundOver()) break;
      position.state.tube.pinnedFlip = false;
      const int size = std::max<int>(2, position.state.tube.size());
      for (int read = walk.below(3); read > 0; --read) {
        UnseenRead unseen;
        unseen.seat = 1;
        unseen.sizeAtUse = static_cast<std::uint8_t>(size + walk.below(kMaxShells - size + 1));
        position.unseenReads.push_back(unseen);
      }
      // Reads print largest tube first, the order they were made in.
      std::sort(position.unseenReads.begin(), position.unseenReads.end(),
                [](const UnseenRead& a, const UnseenRead& b) { return a.sizeAtUse > b.sizeAtUse; });

      const std::string line = notation::printPosition(position);
      countTokens(line, &tokens);
      Position back;
      std::string error;
      ASSERT_TRUE(notation::parsePosition(line, &back, &error)) << error << " in: " << line;
      EXPECT_EQ(notation::printPosition(back), line);
      EXPECT_TRUE(back.state == position.state) << line;
      EXPECT_TRUE(back.dealerMemory == position.dealerMemory) << line;
      EXPECT_EQ(back.unseenReads, position.unseenReads) << line;
    }
  }
  EXPECT_GT(tokens[" phoned="], 200);
  EXPECT_GT(tokens[" dealer="], 100);
}

/// p1 inverts a chamber only p2 has looked at. The counts move with the shell,
/// and p1, who saw nothing, goes on holding the counts from before.
GameState flippedBehindP1(const char* seen) {
  const GameState before =
      parse(std::string("p1=1/1[inv] p2=1/1 tube=1L1B turn=p1 known=p2:0") + seen);
  const std::vector<Outcome> after =
      rules::apply(before, Action::use(Item::Inverter), RuleConfig::doubleOrNothing(1));
  EXPECT_EQ(after.size(), 1u);
  return after.front().state;
}

double worthToP1(const GameState& state) {
  SolveOptions options;
  options.reloadBudget = 0;
  return solve(state, RuleConfig::doubleOrNothing(1), options).value;
}

TEST(RoundTrip, AFlipOfAChamberTheOtherSeatSawIsLostInTheLine) {
  // As a state, whichever shell p2 saw, p1 shoots p2. Half the time the chamber
  // was loaded blank, fires live and wins. Half the time it was loaded live and
  // fires blank, which leaves one blank shell: nobody can be hurt before the
  // tube ends at one charge each, worth a half. 1/2 + 1/2 * 1/2 = 3/4.
  const GameState sawLive = flippedBehindP1("L");
  const GameState sawBlank = flippedBehindP1("B");
  EXPECT_NEAR(worthToP1(sawLive), 0.75, 1e-12);
  EXPECT_NEAR(worthToP1(sawBlank), 0.75, 1e-12);

  // The line holds the moved counts and says nothing of the flip, so a reader
  // takes them for the counts p1 was shown. Two blanks: nobody can be hurt
  // before the tube ends, a half. Two live shells: p1 wins at once.
  EXPECT_EQ(notation::print(sawLive), "p1=1/1 p2=1/1 tube=0L2B turn=p1 known=p2:0B");
  EXPECT_EQ(notation::print(sawBlank), "p1=1/1 p2=1/1 tube=2L0B turn=p1 known=p2:0L");
  EXPECT_NEAR(worthToP1(parse(notation::print(sawLive))), 0.5, 1e-12);
  EXPECT_NEAR(worthToP1(parse(notation::print(sawBlank))), 1.0, 1e-12);
}

/// Open: the notation has no token for this flip. The test above holds what
/// happens now; this one is what a full round trip asks for.
TEST(RoundTrip, DISABLED_AFlipOfAChamberTheOtherSeatSawComesBack) {
  for (const char* seen : {"L", "B"}) {
    const GameState state = flippedBehindP1(seen);
    const GameState back = parse(notation::print(state));
    EXPECT_TRUE(back == state) << notation::print(state);
    EXPECT_NEAR(worthToP1(back), worthToP1(state), 1e-12);
  }
}

}  // namespace
}  // namespace bsr
