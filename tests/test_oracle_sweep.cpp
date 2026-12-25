/// The solver against the independent one in tools/oracle, over every small
/// position of a kind rather than a random draw: first shells and charges
/// alone, then one item type at a time, then each type next to an Adrenaline,
/// then through a reload. The two share no code, so where they differ
/// docs/RULES.md says which is wrong.

#include <gtest/gtest.h>

#if defined(BSR_ORACLE_DIR) && !defined(_WIN32)

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "engine/Notation.h"
#include "engine/Position.h"
#include "solver/Solver.h"

namespace bsr {
namespace {

struct Question {
  std::string mode = "don";
  bool dealer = false;
  int reloads = 0;
  int items = 0;
  int healFloor = 1;
  int seat = 1;
  std::string text;

  std::string line() const {
    std::ostringstream out;
    out << mode << '|' << (dealer ? "dealer" : "optimal") << '|' << reloads << '|' << items << '|'
        << healFloor << '|' << seat << '|' << text;
    return out.str();
  }
};

struct Answer {
  double value = 0.0;
  std::map<std::string, double> rows;
};

Answer solved(const Question& question) {
  Position position;
  std::string error;
  EXPECT_TRUE(notation::parsePosition(question.text, &position, &error))
      << error << " in: " << question.text;
  const std::uint8_t charges = position.state.players[0].maxHp;
  RuleConfig config = RuleConfig::doubleOrNothing(charges);
  if (question.mode == "story") config = RuleConfig::storyRound(2);
  if (question.mode == "mp") {
    config = RuleConfig::multiplayer(position.state.playerCount, charges);
  }
  config.itemsPerLoad = static_cast<std::uint8_t>(question.items);
  config.itemsPerLoadMax = config.itemsPerLoad;
  config.healFloor = static_cast<std::uint8_t>(question.healFloor);
  SolveOptions options;
  options.seat = question.seat - 1;
  options.reloadBudget = question.reloads;
  if (question.dealer) options.opponent = OpponentModel::Dealer;
  const SolveResult result = solve(position, config, options);
  EXPECT_FALSE(result.refused) << question.text;
  EXPECT_FALSE(result.nodeLimitHit) << question.text;

  Answer answer;
  answer.value = result.value;
  const bool mine = result.mover == options.seat;
  for (const ActionValue& row : result.ranked) {
    std::string move = row.action.describe(result.mover);
    // The oracle gives one row a steal, at the best seat to restrain.
    const std::size_t target = move.rfind(" on p");
    if (move.rfind("steal ", 0) == 0 && target != std::string::npos) move.resize(target);
    const auto [at, added] = answer.rows.emplace(move, row.value);
    if (!added) {
      at->second = mine ? std::max(at->second, row.value) : std::min(at->second, row.value);
    }
  }
  return answer;
}

Answer read(const std::string& line) {
  Answer answer;
  std::istringstream in(line);
  std::string field;
  std::getline(in, field, '|');
  answer.value = std::strtod(field.c_str(), nullptr);
  while (std::getline(in, field, '|')) {
    const std::size_t equals = field.rfind('=');
    answer.rows[field.substr(0, equals)] = std::strtod(field.c_str() + equals + 1, nullptr);
  }
  return answer;
}

bool agree(const Answer& mine, const Answer& theirs) {
  constexpr double kTolerance = 1e-9;
  if (std::abs(mine.value - theirs.value) > kTolerance) return false;
  if (mine.rows.size() != theirs.rows.size()) return false;
  return std::all_of(mine.rows.begin(), mine.rows.end(), [&](const auto& row) {
    const auto other = theirs.rows.find(row.first);
    return other != theirs.rows.end() && std::abs(row.second - other->second) <= kTolerance;
  });
}

std::string shown(const Answer& answer) {
  std::ostringstream out;
  out << answer.value;
  for (const auto& [move, value] : answer.rows) out << ", " << move << " " << value;
  return out.str();
}

/// Ask the oracle every question in one run and hold the solver to its answers.
void compare(const std::vector<Question>& questions) {
  if (std::system("python3 -c 'import sys; sys.exit(sys.version_info < (3, 11))' 2>/dev/null") !=
      0) {
    GTEST_SKIP() << "the oracle needs python3 at 3.11 or newer";
  }
  // ctest may run the tests side by side, so the files carry the process id.
  const std::string stem = ::testing::TempDir() + "bsr_oracle_" + std::to_string(getpid());
  const std::string asked = stem + "_questions";
  const std::string told = stem + "_answers";
  {
    std::ofstream out(asked);
    for (const Question& question : questions) out << question.line() << '\n';
  }
  const std::string command = std::string("python3 -B '") + BSR_ORACLE_SCRIPT + "' '" +
                              BSR_ORACLE_DIR + "' <'" + asked + "' >'" + told + "'";
  const int status = std::system(command.c_str());
  std::vector<std::string> answers;
  {
    std::ifstream in(told);
    for (std::string line; std::getline(in, line);) answers.push_back(line);
  }
  std::remove(asked.c_str());
  std::remove(told.c_str());
  ASSERT_TRUE(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0) << command;
  ASSERT_EQ(answers.size(), questions.size());

  int apart = 0;
  for (std::size_t i = 0; i < questions.size(); ++i) {
    const Answer mine = solved(questions[i]);
    const Answer theirs = read(answers[i]);
    if (agree(mine, theirs)) continue;
    if (++apart <= 5) {
      ADD_FAILURE() << questions[i].line() << "\n  solver: " << shown(mine)
                    << "\n  oracle: " << shown(theirs);
    }
  }
  EXPECT_EQ(apart, 0) << "of " << questions.size() << " positions";
  ::testing::Test::RecordProperty("positions", static_cast<int>(questions.size()));
}

/// Every tube of 1 to `most` shells, as the notation writes it.
std::vector<std::string> tubes(int most) {
  std::vector<std::string> out;
  for (int total = 1; total <= most; ++total) {
    for (int live = 0; live <= total; ++live) {
      out.push_back("tube=" + std::to_string(live) + "L" + std::to_string(total - live) + "B");
    }
  }
  return out;
}

std::string seat(int number, int charges, int most, const std::string& hand) {
  std::string out = "p" + std::to_string(number) + "=" + std::to_string(charges) + "/" +
                    std::to_string(most) + "[" + hand + "] ";
  if (hand.empty()) out.erase(out.size() - 3, 2);
  return out;
}

/// `base` asked with the minimising opponent and with the scripted dealer.
void askBoth(std::vector<Question>* out, Question base) {
  base.dealer = false;
  out->push_back(base);
  base.dealer = true;
  out->push_back(base);
}

TEST(OracleSweep, ShellsAndChargesAlone) {
  std::vector<Question> questions;
  for (const std::string& tube : tubes(5)) {
    for (int mine = 1; mine <= 3; ++mine) {
      for (int theirs = 1; theirs <= 3; ++theirs) {
        for (const char* turn : {" turn=p1", " turn=p2"}) {
          for (const char* mark :
               {"", " sawed", " cuffed=p1", " cuffed=p2", " known=p1:0", " known=p2:0"}) {
            std::string extra = mark;
            if (extra.find("known") != std::string::npos) {
              extra += tube.find("=0L") == std::string::npos ? "L" : "B";
            }
            Question question;
            question.text = seat(1, mine, 3, "") + seat(2, theirs, 3, "") + tube + turn + extra;
            askBoth(&questions, question);
          }
        }
      }
    }
  }
  compare(questions);
}

class OracleSweepItem : public ::testing::TestWithParam<const char*> {};

/// One item type: held by either seat, by both, and twice by one.
TEST_P(OracleSweepItem, OnItsOwn) {
  const std::string item = GetParam();
  const std::string pair = item + "," + item;
  const std::vector<std::pair<std::string, std::string>> hands = {
      {item, ""}, {"", item}, {item, item}, {pair, ""}, {"", pair}};
  std::vector<Question> questions;
  for (const std::string& tube : tubes(3)) {
    for (int mine = 1; mine <= 2; ++mine) {
      for (int theirs = 1; theirs <= 2; ++theirs) {
        for (const char* turn : {" turn=p1", " turn=p2"}) {
          for (const auto& [first, second] : hands) {
            Question question;
            question.text = seat(1, mine, 2, first) + seat(2, theirs, 2, second) + tube + turn;
            askBoth(&questions, question);
          }
        }
      }
    }
  }
  compare(questions);
}

/// The same type where the other seat can take it, and next to a saw.
TEST_P(OracleSweepItem, NextToAdrenalineOrASaw) {
  const std::string item = GetParam();
  const std::vector<std::pair<std::string, std::string>> hands = {
      {item, "adr"}, {"adr", item}, {"saw," + item, ""}, {"", item + ",saw"}};
  std::vector<Question> questions;
  for (const std::string& tube : tubes(3)) {
    for (int charges = 1; charges <= 2; ++charges) {
      for (const char* turn : {" turn=p1", " turn=p2"}) {
        for (const auto& [first, second] : hands) {
          Question question;
          question.text = seat(1, charges, 3, first) + seat(2, 2, 3, second) + tube + turn;
          askBoth(&questions, question);
        }
      }
    }
  }
  compare(questions);
}

/// The same type carried through a reload that deals one item a seat: with the
/// first draw of each seat open, with it at its cap, and with a load that
/// repeats the fifth.
TEST_P(OracleSweepItem, ThroughAReload) {
  const std::string item = GetParam();
  std::vector<Question> questions;
  for (const char* tube : {"tube=1L0B", "tube=0L1B"}) {
    for (const char* turn : {" turn=p1", " turn=p2"}) {
      for (const std::string& extra : {std::string(), std::string(" tally=p1:mg+3 tally=p2:beer+2"),
                                       std::string(" load=5:1L2B:1")}) {
        for (const bool first : {true, false}) {
          Question question;
          question.reloads = 1;
          question.items = 1;
          question.text = seat(1, 2, 2, first ? item : "") + seat(2, 2, 2, first ? "" : item) +
                          tube + turn + extra;
          askBoth(&questions, question);
        }
      }
    }
  }
  compare(questions);
}

INSTANTIATE_TEST_SUITE_P(EachType, OracleSweepItem,
                         ::testing::Values("mg", "beer", "cig", "cuff", "saw", "phone", "adr",
                                           "inv", "med"),
                         [](const auto& type) { return std::string(type.param); });

/// Story items on the third stage's charges, where a wire can be cut.
TEST(OracleSweep, StoryItemsBelowTheHealFloor) {
  std::vector<Question> questions;
  for (const char* item : {"mg", "beer", "cig", "cuff", "saw"}) {
    for (const std::string& tube : tubes(3)) {
      for (int charges = 1; charges <= 3; ++charges) {
        for (const char* turn : {" turn=p1", " turn=p2"}) {
          Question question;
          question.mode = "story";
          question.healFloor = 2;
          question.text = seat(1, charges, 5, std::string("saw,") + item) +
                          seat(2, 2, 5, std::string("cig,") + item) + tube + turn;
          askBoth(&questions, question);
        }
      }
    }
  }
  compare(questions);
}

/// Three seats, each multiplayer type held by the seat to move and by the next.
TEST(OracleSweep, MultiplayerItemsAtThreeSeats) {
  std::vector<Question> questions;
  for (const char* item :
       {"mg", "beer", "cig", "saw", "phone", "adr", "inv", "med", "jam", "rem"}) {
    for (const std::string& tube : tubes(3)) {
      for (int advised = 1; advised <= 3; ++advised) {
        for (const char* turn : {" turn=p1", " turn=p2 dir=ccw"}) {
          Question question;
          question.mode = "mp";
          question.seat = advised;
          question.text = seat(1, 1, 2, item) + seat(2, 2, 2, std::string("adr,") + item) +
                          seat(3, 1, 2, "") + tube + turn;
          questions.push_back(question);
        }
      }
    }
  }
  compare(questions);
}

}  // namespace
}  // namespace bsr

#endif
