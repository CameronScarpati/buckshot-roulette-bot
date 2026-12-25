/// The shape of what `advisor --json` prints, which other programs read.
///
/// One position of each kind goes through the advisor itself: a shot at each
/// target, every item, a steal, a turn lost to handcuffs, a finished round, an
/// empty tube, the scripted dealer to move and a refusal. Each answer has to be
/// one line holding one JSON object, with exactly the keys below, in this
/// order, each of its type. A text the advisor cannot read is an error: nothing
/// on standard output, one line on standard error and exit code 1.

#include <gtest/gtest.h>

#if defined(BSR_ADVISOR_PATH) && !defined(_WIN32)

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace bsr {
namespace {

/// A JSON value, with numbers kept as they were written and keys in the order
/// they came.
struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  std::string text;  ///< a number or a string as written, or true or false
  std::vector<Json> items;
  std::vector<std::pair<std::string, Json>> members;

  const Json* find(const std::string& key) const {
    for (const auto& [name, value] : members) {
      if (name == key) return &value;
    }
    return nullptr;
  }
};

/// A strict reader of the JSON grammar, less string escapes, which the output
/// has no use for: a backslash is refused.
class JsonReader {
 public:
  explicit JsonReader(const std::string& text) : text_(text) {}

  bool read(Json* out) {
    if (!value(out)) return false;
    space();
    return at_ == text_.size();
  }

 private:
  void space() {
    while (at_ < text_.size() && std::string(" \t\r\n").find(text_[at_]) != std::string::npos) {
      ++at_;
    }
  }
  bool take(char c) {
    space();
    if (at_ >= text_.size() || text_[at_] != c) return false;
    ++at_;
    return true;
  }
  bool word(const std::string& name) {
    if (text_.compare(at_, name.size(), name) != 0) return false;
    at_ += name.size();
    return true;
  }
  bool digits() {
    const std::size_t from = at_;
    while (at_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[at_])) != 0) ++at_;
    return at_ > from;
  }
  bool string(std::string* out) {
    if (!take('"')) return false;
    const std::size_t from = at_;
    while (at_ < text_.size() && text_[at_] != '"') {
      if (text_[at_] == '\\' || static_cast<unsigned char>(text_[at_]) < 0x20) return false;
      ++at_;
    }
    if (at_ >= text_.size()) return false;
    *out = text_.substr(from, at_ - from);
    ++at_;
    return true;
  }
  bool number(std::string* out) {
    const std::size_t from = at_;
    if (at_ < text_.size() && text_[at_] == '-') ++at_;
    const std::size_t whole = at_;
    if (!digits() || (text_[whole] == '0' && at_ > whole + 1)) return false;
    if (at_ < text_.size() && text_[at_] == '.') {
      ++at_;
      if (!digits()) return false;
    }
    *out = text_.substr(from, at_ - from);
    return true;
  }
  bool value(Json* out) {
    space();
    if (at_ >= text_.size()) return false;
    const char c = text_[at_];
    if (c == '{') {
      out->type = Json::Type::Object;
      ++at_;
      if (take('}')) return true;
      do {
        std::string key;
        Json member;
        if (!string(&key) || !take(':') || !value(&member)) return false;
        out->members.emplace_back(key, member);
      } while (take(','));
      return take('}');
    }
    if (c == '[') {
      out->type = Json::Type::Array;
      ++at_;
      if (take(']')) return true;
      do {
        Json item;
        if (!value(&item)) return false;
        out->items.push_back(item);
      } while (take(','));
      return take(']');
    }
    if (c == '"') {
      out->type = Json::Type::String;
      return string(&out->text);
    }
    for (const std::string name : {"true", "false"}) {
      if (!word(name)) continue;
      out->type = Json::Type::Bool;
      out->text = name;
      return true;
    }
    if (word("null")) return true;
    out->type = Json::Type::Number;
    return number(&out->text);
  }

  const std::string& text_;
  std::size_t at_ = 0;
};

struct AdvisorRun {
  int code = -1;
  std::string output;
  std::string errors;
};

std::string slurp(const std::string& path) {
  std::ifstream in(path);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

/// Run the advisor on `position`. ctest runs every test in a process of its
/// own, possibly side by side, so the files carry the process id.
AdvisorRun advise(const std::string& position, const std::string& flags = "") {
  const std::string stem = ::testing::TempDir() + "bsr_json_" + std::to_string(getpid()) + "_";
  const std::string outFile = stem + "out.txt";
  const std::string errorFile = stem + "err.txt";
  const std::string command = std::string("'") + BSR_ADVISOR_PATH + "' --position '" + position +
                              "' --reloads 0 --json " + flags + " </dev/null >'" + outFile +
                              "' 2>'" + errorFile + "'";
  const int status = std::system(command.c_str());
  AdvisorRun run;
  if (status != -1 && WIFEXITED(status)) run.code = WEXITSTATUS(status);
  run.output = slurp(outFile);
  run.errors = slurp(errorFile);
  std::remove(outFile.c_str());
  std::remove(errorFile.c_str());
  return run;
}

using Shape = std::vector<std::pair<std::string, Json::Type>>;

void expectShape(const Json& object, const Shape& shape, const std::string& where) {
  ASSERT_EQ(object.type, Json::Type::Object) << where;
  ASSERT_EQ(object.members.size(), shape.size()) << where;
  for (std::size_t i = 0; i < shape.size(); ++i) {
    EXPECT_EQ(object.members[i].first, shape[i].first) << where;
    EXPECT_EQ(static_cast<int>(object.members[i].second.type), static_cast<int>(shape[i].second))
        << where << ": " << shape[i].first;
  }
}

/// A probability: one digit, a point and twelve decimals, from 0 to 1.
void expectProbability(const Json& value, const std::string& where) {
  EXPECT_EQ(value.text.size(), 14u) << where << ": " << value.text;
  EXPECT_EQ(value.text.find('.'), 1u) << where << ": " << value.text;
  const double number = std::atof(value.text.c_str());
  EXPECT_GE(number, 0.0) << where;
  EXPECT_LE(number, 1.0) << where;
}

/// A count: digits only.
void expectCount(const Json& value, const std::string& where) {
  EXPECT_EQ(value.text.find_first_not_of("0123456789"), std::string::npos)
      << where << ": " << value.text;
}

/// Run the advisor, hold the answer to the shape every answer has, and return
/// it.
Json answer(const std::string& position, const std::string& flags = "") {
  const AdvisorRun run = advise(position, flags);
  EXPECT_EQ(run.code, 0) << position << "\n" << run.errors;
  EXPECT_EQ(run.errors, "") << position;
  EXPECT_EQ(std::count(run.output.begin(), run.output.end(), '\n'), 1) << run.output;
  Json json;
  EXPECT_TRUE(JsonReader(run.output).read(&json)) << position << "\n" << run.output;
  using T = Json::Type;
  expectShape(json,
              {{"value", T::Number},
               {"mover", T::String},
               {"opponent", T::String},
               {"refused", T::Bool},
               {"reason", T::String},
               {"actions", T::Array},
               {"nodes", T::Number},
               {"truncated", T::Bool},
               {"budgetReached", T::Bool},
               {"nodeLimitHit", T::Bool},
               {"reloadsSearched", T::Number},
               {"settled", T::Bool}},
              position);
  if (::testing::Test::HasFatalFailure()) return Json{};
  // A reason goes with a refusal and with nothing else.
  EXPECT_EQ(json.find("reason")->text.empty(), json.find("refused")->text == "false") << position;
  expectProbability(*json.find("value"), position);
  expectCount(*json.find("nodes"), position);
  expectCount(*json.find("reloadsSearched"), position);
  for (const Json& row : json.find("actions")->items) {
    expectShape(row, {{"action", T::String}, {"value", T::Number}, {"spendsOnly", T::Bool}},
                position);
    if (::testing::Test::HasFatalFailure()) return Json{};
    expectProbability(*row.find("value"), position);
  }
  return json;
}

std::string text(const Json& json, const std::string& key) {
  const Json* value = json.find(key);
  EXPECT_NE(value, nullptr) << key;
  return value == nullptr ? "" : value->text;
}

/// The names of the moves an answer lists, sorted.
std::vector<std::string> moves(const Json& json) {
  std::vector<std::string> names;
  const Json* actions = json.find("actions");
  EXPECT_NE(actions, nullptr);
  if (actions == nullptr) return names;
  for (const Json& row : actions->items) names.push_back(text(row, "action"));
  std::sort(names.begin(), names.end());
  return names;
}

TEST(JsonOutput, AShotNamesItsTarget) {
  // 1L1B on one charge each: either shot wins half the time.
  const Json two = answer("p1=1/1 p2=1/1 tube=1L1B turn=p1");
  EXPECT_EQ(moves(two), (std::vector<std::string>{"shoot p2", "shoot self"}));
  EXPECT_EQ(text(two, "value"), "0.500000000000");
  EXPECT_EQ(text(two, "mover"), "p1");
  EXPECT_EQ(text(two, "opponent"), "solver");
  EXPECT_EQ(text(two, "refused"), "false");
  const Json four = answer("p1=1/1 p2=1/1 p3=1/1 p4=1/1 tube=1L1B turn=p1", "--mode mp");
  EXPECT_EQ(moves(four),
            (std::vector<std::string>{"shoot p2", "shoot p3", "shoot p4", "shoot self"}));
  EXPECT_EQ(text(four, "opponent"), "paranoid");
}

TEST(JsonOutput, EveryItemIsNamedAsItIsUsed) {
  const std::vector<std::pair<std::string, std::string>> singlePlayer = {
      {"mg", "use Magnifying Glass"},  {"beer", "use Beer"},    {"cig", "use Cigarettes"},
      {"cuff", "use Handcuffs on p2"}, {"saw", "use Hand Saw"}, {"phone", "use Burner Phone"},
      {"adr", "use Adrenaline"},       {"inv", "use Inverter"}, {"med", "use Expired Medicine"}};
  for (const auto& [token, name] : singlePlayer) {
    EXPECT_EQ(moves(answer("p1=1/2[" + token + "] p2=1/2 tube=1L2B turn=p1")),
              (std::vector<std::string>{"shoot p2", "shoot self", name}))
        << token;
  }
  EXPECT_EQ(moves(answer("p1=1/2[jam,rem] p2=1/2 p3=1/2 tube=1L1B turn=p1", "--mode mp")),
            (std::vector<std::string>{"shoot p2", "shoot p3", "shoot self", "use Jammer on p2",
                                      "use Jammer on p3", "use Remote"}));
}

TEST(JsonOutput, ACopyIsNumberedWhenItsTypeSitsInTwoPlaces) {
  // Only the dealer's script reads the order of a hand. The other models sort
  // it first, which puts the copies side by side.
  EXPECT_EQ(moves(answer("p1=1/2[beer,mg,beer] p2=1/2 tube=1L2B turn=p1", "--opponent dealer")),
            (std::vector<std::string>{"shoot p2", "shoot self", "use Beer #1", "use Beer #2",
                                      "use Magnifying Glass"}));
}

TEST(JsonOutput, AStealNamesTheItemAndItsOwner) {
  EXPECT_EQ(
      moves(answer("p1=1/2[adr] p2=1/2[saw,cuff] tube=1L2B turn=p1")),
      (std::vector<std::string>{"shoot p2", "shoot self", "steal Hand Saw from p2 and use it",
                                "steal Handcuffs from p2 and use it on p2", "use Adrenaline"}));
}

TEST(JsonOutput, AnItemSpentForNothingIsMarked) {
  const Json json = answer("p1=2/2[cig] p2=2/2 tube=1L1B turn=p1");
  for (const Json& row : json.find("actions")->items) {
    EXPECT_EQ(text(row, "spendsOnly"), text(row, "action") == "use Cigarettes" ? "true" : "false");
  }
}

TEST(JsonOutput, ATurnLostToHandcuffsReportsTheSeatThatMoves) {
  // A seat with a turn always has two shots to choose from, so the only forced
  // step is the turn a cuffed seat loses. The answer is about the seat after it.
  const Json json = answer("p1=1/1 p2=1/1 tube=1L1B turn=p1 cuffed=p1");
  EXPECT_EQ(text(json, "mover"), "p2");
  EXPECT_EQ(moves(json), (std::vector<std::string>{"shoot p1", "shoot self"}));
}

TEST(JsonOutput, AFinishedRoundHasAValueAndNoMoves) {
  const Json lost = answer("p1=0/2 p2=1/2 tube=1L1B turn=p2");
  EXPECT_TRUE(moves(lost).empty());
  EXPECT_EQ(text(lost, "value"), "0.000000000000");
  EXPECT_EQ(text(lost, "refused"), "false");
  const Json won = answer("p1=1/2 p2=0/2 tube=1L1B turn=p1");
  EXPECT_TRUE(moves(won).empty());
  EXPECT_EQ(text(won, "value"), "1.000000000000");
}

TEST(JsonOutput, AnEmptyTubeAndADealersTurnListNoMoves) {
  const Json empty = answer("p1=1/2 p2=1/2 tube=0L0B turn=p1");
  EXPECT_TRUE(moves(empty).empty());
  EXPECT_EQ(text(empty, "value"), "0.500000000000");
  const Json dealer = answer("p1=1/1 p2=1/1 tube=2L1B turn=p2", "--opponent dealer");
  EXPECT_TRUE(moves(dealer).empty());
  EXPECT_EQ(text(dealer, "mover"), "p2");
  EXPECT_EQ(text(dealer, "opponent"), "dealer");
  EXPECT_EQ(text(dealer, "refused"), "false");
}

TEST(JsonOutput, ARefusalIsAnAnswerWithTheFlagAndTheReason) {
  // The position reads, and the solver has no answer for it: a dealer's memory
  // means nothing to the minimising opponent.
  const Json json = answer("p1=2/2 p2=2/2 tube=1L1B turn=p2 sawed dealer=aim:p1");
  EXPECT_EQ(text(json, "refused"), "true");
  EXPECT_EQ(text(json, "reason"), "dealer describes the scripted dealer; use --opponent dealer");
  EXPECT_TRUE(moves(json).empty());
  EXPECT_EQ(text(json, "nodes"), "0");
}

TEST(JsonOutput, ARefusalNamesTheSeatToMove) {
  // Each is refused because phoned= names the advised seat, whoever moves.
  const std::vector<std::pair<std::string, std::string>> cases = {
      {"p1=2/2 p2=2/2 tube=1L1B turn=p1 phoned=p1@2", "p1"},
      {"p1=2/2 p2=2/2 tube=1L1B turn=p2 phoned=p1@2", "p2"},
      // A cuffed seat loses its turn, so the seat after it moves, as in an answer.
      {"p1=2/2 p2=2/2 tube=1L1B turn=p1 cuffed=p1 phoned=p1@2", "p2"},
      {"p1=2/2 p2=2/2 p3=2/2 tube=1L1B turn=p3 phoned=p1@2", "p3"},
  };
  for (const auto& [position, mover] : cases) {
    const Json json = answer(position, "--mode mp");
    EXPECT_EQ(text(json, "refused"), "true") << position;
    EXPECT_EQ(text(json, "mover"), mover) << position;
  }
}

TEST(JsonOutput, AnInvalidPositionIsOneLineOnStandardError) {
  const std::vector<std::pair<std::string, std::string>> cases = {
      {"p1=2/2 tube=1L1B", "a position needs at least two seats, as in p1=3/4 p2=3/4\n"},
      {"p1=2/2 p2=2/2 tube=1L1B known=p1:2L", "offset 2 is past the end of the tube\n"},
      {"p1=2/2 p2=2/2 tube=1L1B known=p1:0L,1L", "more shells are known than the tube holds\n"},
      {"p1=2/2[bee] p2=2/2 tube=1L1B", "no item is called bee\n"},
  };
  for (const auto& [position, message] : cases) {
    const AdvisorRun run = advise(position);
    EXPECT_EQ(run.code, 1) << position;
    EXPECT_EQ(run.output, "") << position;
    EXPECT_EQ(run.errors, message) << position;
  }
}

}  // namespace
}  // namespace bsr

#endif  // BSR_ADVISOR_PATH and not Windows
