/// Defects still open: places where the engine or the solver departs from a rule
/// the documents state. Each test holds the behaviour the document asks for, so
/// it fails until the defect is fixed, and is disabled until then. Run them with
/// --gtest_also_run_disabled_tests.

#include <gtest/gtest.h>

#include <string>

#include "engine/Notation.h"
#include "solver/Solver.h"

namespace bsr {
namespace {

Position parse(const std::string& text) {
  Position position;
  std::string error;
  EXPECT_TRUE(notation::parsePosition(text, &position, &error)) << error << " in: " << text;
  return position;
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

}  // namespace
}  // namespace bsr
