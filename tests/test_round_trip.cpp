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
  for (const char* token : {" sawed", " inverted", " flipped", " restraintused", " cuffed=",
                            " skipped=", " known=p1", " known=p2", " load=5:", " tally=p1",
                            " tally=p2", " dir=ccw", " phoned=", " dealer=", "[", "0/"}) {
    if (line.find(token) != std::string::npos) ++(*tokens)[token];
  }
}

/// `state` through the notation and back, as a state and as a line.
void expectRoundTrip(const GameState& state, Tokens* tokens) {
  const std::string line = notation::print(state);
  countTokens(line, tokens);
  const GameState back = parse(line);
  EXPECT_EQ(notation::print(back), line);
  EXPECT_TRUE(back == state) << line;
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
       {" sawed", " inverted", " flipped", " restraintused", " cuffed=", " skipped=", " known=p1",
        " known=p2", " load=5:", " tally=p1", " tally=p2", "[", "0/"}) {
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

TEST(RoundTrip, TheFlippedTokenIsWhatTellsTheOldCountsFromTheNew) {
  // As a state, whichever shell p2 saw, p1 shoots p2. Half the time the chamber
  // was loaded blank, fires live and wins. Half the time it was loaded live and
  // fires blank, which leaves one blank shell: nobody can be hurt before the
  // tube ends at one charge each, worth a half. 1/2 + 1/2 * 1/2 = 3/4.
  const GameState sawLive = flippedBehindP1("L");
  const GameState sawBlank = flippedBehindP1("B");
  EXPECT_NEAR(worthToP1(sawLive), 0.75, 1e-12);
  EXPECT_NEAR(worthToP1(sawBlank), 0.75, 1e-12);

  // The line holds the moved counts and says that they moved.
  EXPECT_EQ(notation::print(sawLive), "p1=1/1 p2=1/1 tube=0L2B turn=p1 flipped known=p2:0B");
  EXPECT_EQ(notation::print(sawBlank), "p1=1/1 p2=1/1 tube=2L0B turn=p1 flipped known=p2:0L");

  // Without the token the counts are the ones p1 was shown. Two blanks: nobody
  // can be hurt before the tube ends, a half. Two live shells: p1 wins at once.
  EXPECT_NEAR(worthToP1(parse("p1=1/1 p2=1/1 tube=0L2B turn=p1 known=p2:0B")), 0.5, 1e-12);
  EXPECT_NEAR(worthToP1(parse("p1=1/1 p2=1/1 tube=2L0B turn=p1 known=p2:0L")), 1.0, 1e-12);
}

TEST(RoundTrip, AFlipOfAChamberTheOtherSeatSawComesBack) {
  for (const char* seen : {"L", "B"}) {
    const GameState state = flippedBehindP1(seen);
    const GameState back = parse(notation::print(state));
    EXPECT_TRUE(back == state) << notation::print(state);
    EXPECT_NEAR(worthToP1(back), worthToP1(state), 1e-12);
  }
}

/// Every place of `line` with one character put in that no token holds there
/// must be refused, since a parser that reads past it answers for a position
/// nobody wrote.
void expectStraysRefused(const std::string& line) {
  for (const char stray : {'z', '=', '[', ']', ','}) {
    for (std::size_t at = 0; at <= line.size(); ++at) {
      const std::string text = line.substr(0, at) + stray + line.substr(at);
      Position position;
      std::string error;
      EXPECT_FALSE(notation::parsePosition(text, &position, &error)) << text;
    }
  }
}

TEST(RoundTrip, AStrayCharacterAnywhereInAPositionIsRefused) {
  // One line with each token, then lines from play.
  for (const char* line :
       {"p1=2/4[saw,mg] p2=4/4[beer] tube=2L3B turn=p1 sawed inverted",
        "p1=2/2 p2=2/2 tube=2L1B turn=p1 flipped known=p2:0B cuffed=p2",
        "p1=2/2 p2=2/2 p3=2/2 tube=2L2B turn=p1 skipped=p2 dir=ccw restraintused",
        "p1=2/4 p2=2/4[cig] tube=1L3B turn=p2 sawed known=p1:1L phoned=p2@5,4 dealer=aim:p1,med"}) {
    Position position;
    std::string error;
    ASSERT_TRUE(notation::parsePosition(line, &position, &error)) << error << " in: " << line;
    expectStraysRefused(line);
  }
  for (std::uint32_t round = 0; round < 12; ++round) {
    RandomWalk walk(RuleConfig::doubleOrNothing(4), 2, 4, 57000 + round);
    do {
      expectStraysRefused(notation::print(walk.state()));
    } while (walk.step());
  }
}

}  // namespace
}  // namespace bsr
