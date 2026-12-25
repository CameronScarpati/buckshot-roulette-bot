/// Rules in docs/RULES.md that no other file holds directly: what each mode
/// starts from, what a load leaves and deals at tables of two and more, the
/// multiplayer items, the conditions of the dealer's item scan, and the
/// approximations every answer names.

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "engine/Dealer.h"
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

/// Every branch of `action`, printed, with its probability.
std::map<std::string, double> outcomes(const std::string& position, const Action& action,
                                       const RuleConfig& config) {
  std::map<std::string, double> out;
  for (const Outcome& outcome : rules::apply(parse(position), action, config)) {
    out[notation::print(outcome.state)] += outcome.probability;
  }
  return out;
}

using Expected = std::map<std::string, double>;

bool offers(const std::string& position, const RuleConfig& config, const std::string& move) {
  const GameState state = parse(position);
  for (const Action& action : rules::legalActions(state, config)) {
    if (action.describe(state.current) == move) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Modes and settings
// ---------------------------------------------------------------------------

const std::vector<Item> kBase = {Item::MagnifyingGlass, Item::Beer, Item::Cigarettes,
                                 Item::Handcuffs, Item::HandSaw};

TEST(RuleTable, EachStoryStageStartsFromItsOwnSettings) {
  struct Stage {
    int charges, items, healFloor;
    std::vector<Item> pool;
  };
  const std::vector<Stage> stages = {{2, 0, 1, {}}, {4, 2, 1, kBase}, {5, 4, 2, kBase}};
  for (std::size_t i = 0; i < stages.size(); ++i) {
    const RuleConfig config = RuleConfig::storyRound(static_cast<int>(i) + 1);
    EXPECT_EQ(config.mode, Mode::Story);
    EXPECT_EQ(config.charges, stages[i].charges);
    EXPECT_EQ(config.itemsPerLoad, stages[i].items);
    EXPECT_EQ(config.itemsPerLoadMax, stages[i].items);
    EXPECT_EQ(config.itemsDealtPerLoad(), stages[i].items);
    EXPECT_EQ(config.healFloor, stages[i].healFloor);
    EXPECT_EQ(config.itemPool, stages[i].pool);
    EXPECT_EQ(config.itemLimit, 8);
    EXPECT_EQ(config.reloadTurn, ReloadTurn::PlayerFirst);
    EXPECT_TRUE(config.sawSurvivesReload);
    EXPECT_TRUE(config.dealerSeatBlankKeepsSaw);
    EXPECT_TRUE(config.reloadClearsCuffs);
    EXPECT_FALSE(config.repeatFifthLoad);
    EXPECT_TRUE(config.loadTable.empty());
  }
}

TEST(RuleTable, DoubleOrNothingStartsFromItsOwnSettings) {
  const RuleConfig config = RuleConfig::doubleOrNothing();
  std::vector<Item> nine = kBase;
  nine.insert(nine.end(),
              {Item::BurnerPhone, Item::Adrenaline, Item::Inverter, Item::ExpiredMedicine});
  EXPECT_EQ(config.mode, Mode::DoubleOrNothing);
  EXPECT_EQ(config.itemPool, nine);
  EXPECT_EQ(config.charges, 4);
  EXPECT_EQ(config.itemsPerLoad, 2);
  EXPECT_EQ(config.itemsPerLoadMax, 5);
  EXPECT_EQ(config.itemsDealtPerLoad(), 4);
  EXPECT_EQ(config.itemLimit, 8);
  EXPECT_EQ(config.healFloor, 1);
  EXPECT_EQ(config.reloadTurn, ReloadTurn::PlayerFirst);
  EXPECT_TRUE(config.sawSurvivesReload);
  EXPECT_TRUE(config.dealerSeatBlankKeepsSaw);
  EXPECT_TRUE(config.reloadClearsCuffs);
  EXPECT_TRUE(config.repeatFifthLoad);
  EXPECT_EQ(config.loadTable.size(), 7u);
  EXPECT_EQ(config.medicineSuccess, 0.5);
  EXPECT_EQ(config.medicineHeal, 2);
}

TEST(RuleTable, MultiplayerStartsFromItsOwnSettings) {
  const RuleConfig config = RuleConfig::multiplayer(4);
  const std::vector<Item> pool = {
      Item::MagnifyingGlass, Item::Beer,       Item::Cigarettes, Item::HandSaw,
      Item::BurnerPhone,     Item::Adrenaline, Item::Inverter,   Item::ExpiredMedicine,
      Item::Jammer,          Item::Remote};
  EXPECT_EQ(config.mode, Mode::Multiplayer);
  EXPECT_EQ(config.itemPool, pool) << "the nine without Handcuffs, with Jammer and Remote";
  EXPECT_EQ(config.charges, 4);
  EXPECT_EQ(config.itemsPerLoad, 2);
  EXPECT_EQ(config.itemsPerLoadMax, 2);
  EXPECT_EQ(config.itemLimit, 8);
  EXPECT_EQ(config.healFloor, 1);
  EXPECT_EQ(config.reloadTurn, ReloadTurn::KeepCurrent);
  EXPECT_FALSE(config.sawSurvivesReload);
  EXPECT_FALSE(config.dealerSeatBlankKeepsSaw);
  EXPECT_TRUE(config.reloadClearsCuffs);
  EXPECT_FALSE(config.repeatFifthLoad);
  EXPECT_TRUE(config.loadTable.empty());
  EXPECT_EQ(config.medicineSuccess, 0.5);
  EXPECT_EQ(config.medicineHeal, 2);
}

// ---------------------------------------------------------------------------
// Loads
// ---------------------------------------------------------------------------

TEST(RuleTable, StoryAndMultiplayerLoadsAreEvenOverTotalsThenOverLiveCounts) {
  // A total of 2 to 8, each 1/7, then a live count of 1 to total - 1, each as
  // likely: 1 + 2 + ... + 7 = 28 loads.
  for (const RuleConfig& config : {RuleConfig::storyRound(1), RuleConfig::storyRound(2),
                                   RuleConfig::storyRound(3), RuleConfig::multiplayer(3)}) {
    std::map<std::pair<int, int>, double> loads;
    for (const auto& [live, blank, chance] : rules::loadDistribution(config)) {
      loads[{live, blank}] += chance;
    }
    EXPECT_EQ(loads.size(), 28u);
    for (int total = 2; total <= 8; ++total) {
      for (int live = 1; live < total; ++live) {
        const double chance = loads[{live, total - live}];
        EXPECT_NEAR(chance, 1.0 / 7.0 / (total - 1), 1e-12) << live << "L" << total - live << "B";
      }
    }
  }
}

TEST(RuleTable, ABeerLeavesTheSawAndOneOnTheLastShellBringsTheNextLoad) {
  // Racking a shell is not a shot. On the last shell the tube is empty at once,
  // and after the load p1 moves whoever racked it, with the barrel still sawed.
  const RuleConfig config = RuleConfig::doubleOrNothing(2);
  EXPECT_EQ(
      outcomes("p1=2/2[beer] p2=2/2 tube=1L1B turn=p1 sawed", Action::use(Item::Beer), config),
      (Expected{{"p1=2/2 p2=2/2 tube=0L1B turn=p1 sawed", 0.5},
                {"p1=2/2 p2=2/2 tube=1L0B turn=p1 sawed", 0.5}}));

  const std::vector<Outcome> last = rules::apply(
      parse("p1=2/2 p2=2/2[beer] tube=0L1B turn=p2 sawed"), Action::use(Item::Beer), config);
  ASSERT_EQ(last.size(), 1u);
  EXPECT_TRUE(last[0].state.needsReload());
  EXPECT_EQ(last[0].state.current, 1);
  const std::vector<Outcome> loads = rules::reloadOutcomes(last[0].state, config, false);
  ASSERT_EQ(loads.size(), 7u);
  for (const Outcome& load : loads) {
    EXPECT_FALSE(load.state.needsReload());
    EXPECT_EQ(load.state.current, 0);
    EXPECT_TRUE(load.state.tube.sawed);
  }
}

TEST(RuleTable, ALoadReleasesACuffedSeatAndOneOwedATurn) {
  for (const RuleConfig& config : {RuleConfig::storyRound(2), RuleConfig::doubleOrNothing(2)}) {
    for (const char* held : {"cuffed=p2", "skipped=p2"}) {
      const std::string text = std::string("p1=2/2 p2=2/2 tube=0L0B turn=p1 ") + held;
      for (const Outcome& load : rules::reloadOutcomes(parse(text), config, false)) {
        EXPECT_FALSE(load.state.players[1].cuffed) << text;
        EXPECT_FALSE(load.state.players[1].skipConsumed) << text;
      }
    }
  }
}

TEST(RuleTable, AMultiplayerLoadKeepsTheTurnReleasesJammersAndSkipsTheDead) {
  const RuleConfig config = RuleConfig::multiplayer(4, 2);
  const std::vector<Outcome> loads = rules::reloadOutcomes(
      parse("p1=2/2 p2=0/2 p3=2/2 p4=1/2 tube=0L0B turn=p3 cuffed=p4"), config, true);
  ASSERT_EQ(loads.size(), 28u);
  for (const Outcome& load : loads) {
    EXPECT_EQ(load.state.current, 2) << "the seat to move keeps the turn";
    EXPECT_FALSE(load.state.players[3].cuffed);
    EXPECT_EQ(load.state.players[0].itemCount(), 2);
    EXPECT_EQ(load.state.players[1].itemCount(), 0) << "only living seats are dealt items";
    EXPECT_EQ(load.state.players[2].itemCount(), 2);
    EXPECT_EQ(load.state.players[3].itemCount(), 2);
  }

  // Told to start from the first seat, a load passes over it once it is dead.
  RuleConfig first = RuleConfig::multiplayer(3, 2);
  first.reloadTurn = ReloadTurn::PlayerFirst;
  const std::vector<Outcome> passed =
      rules::reloadOutcomes(parse("p1=0/2 p2=2/2 p3=2/2 tube=0L0B turn=p3"), first, true);
  ASSERT_FALSE(passed.empty());
  for (const Outcome& load : passed) EXPECT_EQ(load.state.current, 1);
}

TEST(RuleTable, AFiredShellIsPublic) {
  // p1 alone knew the chamber was blank. Once it is fired both seats count the
  // same shells and nobody has a private mark left.
  const std::string known = "p1=2/2 p2=2/2 tube=2L1B turn=p1 known=p1:0B";
  EXPECT_EQ(outcomes(known, Action::shoot(1), RuleConfig::doubleOrNothing(2)),
            (Expected{{"p1=2/2 p2=2/2 tube=2L0B turn=p2", 1.0}}));
}

// ---------------------------------------------------------------------------
// Turns, restraints and the multiplayer items
// ---------------------------------------------------------------------------

TEST(RuleTable, ASeatCuffedOnceMayBeCuffedAgainAfterItsTurn) {
  // Skipped, owed a turn, then free again once it has played that turn.
  const RuleConfig config = RuleConfig::doubleOrNothing(2);
  const std::string cuffs = "use Handcuffs on p2";
  GameState state = parse("p1=2/2[cuff,cuff] p2=2/2 tube=0L4B turn=p1");
  ASSERT_TRUE(offers(notation::print(state), config, cuffs));
  state = rules::apply(state, Action::useOn(Item::Handcuffs, 1), config)[0].state;
  EXPECT_FALSE(offers(notation::print(state), config, cuffs)) << "already cuffed";
  state = rules::apply(state, Action::shoot(1), config)[0].state;
  EXPECT_EQ(state.current, 0) << "p2 is skipped";
  EXPECT_FALSE(offers(notation::print(state), config, cuffs)) << "p2 is owed a turn";
  state = rules::apply(state, Action::shoot(1), config)[0].state;
  EXPECT_EQ(state.current, 1) << "p2 plays the turn it was owed";
  state = rules::apply(state, Action::shoot(0), config)[0].state;
  EXPECT_EQ(state.current, 0);
  EXPECT_TRUE(offers(notation::print(state), config, cuffs));
}

TEST(RuleTable, AFatalDoseEndsTheRoundOrPassesTheTurn) {
  // Using an item keeps the turn unless its user dies of it.
  const Action dose = Action::use(Item::ExpiredMedicine);
  EXPECT_EQ(
      outcomes("p1=1/4[med] p2=1/4 p3=1/4 tube=1L1B turn=p1", dose, RuleConfig::multiplayer(3)),
      (Expected{{"p1=3/4 p2=1/4 p3=1/4 tube=1L1B turn=p1", 0.5},
                {"p1=0/4 p2=1/4 p3=1/4 tube=1L1B turn=p2", 0.5}}));
  const std::vector<Outcome> two = rules::apply(parse("p1=1/4[med] p2=1/4 tube=1L1B turn=p1"), dose,
                                                RuleConfig::doubleOrNothing());
  ASSERT_EQ(two.size(), 2u);
  EXPECT_NE(two[0].state.roundOver(), two[1].state.roundOver());
}

TEST(RuleTable, ARoundOfThreeEndsWhenOneSeatIsLeft) {
  const RuleConfig config = RuleConfig::multiplayer(3, 1);
  GameState state = parse("p1=1/1 p2=1/1 p3=1/1 tube=3L0B turn=p1");
  state = rules::apply(state, Action::shoot(1), config)[0].state;
  EXPECT_FALSE(state.roundOver());
  EXPECT_EQ(state.current, 2) << "the turn order passes over the seat that is out";
  state = rules::apply(state, Action::shoot(0), config)[0].state;
  EXPECT_TRUE(state.roundOver());
  EXPECT_TRUE(rules::legalActions(state, config).empty());
}

TEST(RuleTable, AJammerSkipsASeatAndIsTheOnlyRestraintOfItsTurn) {
  const RuleConfig config = RuleConfig::multiplayer(3, 2);
  const std::string start = "p1=2/2[jam,jam] p2=2/2 p3=2/2 tube=0L3B turn=p1";
  EXPECT_TRUE(offers(start, config, "use Jammer on p2"));
  EXPECT_TRUE(offers(start, config, "use Jammer on p3"));
  GameState state = rules::apply(parse(start), Action::useOn(Item::Jammer, 1), config)[0].state;
  EXPECT_EQ(state.current, 0);
  // p3 is free, so only the one-restraint rule keeps the second Jammer back.
  EXPECT_FALSE(offers(notation::print(state), config, "use Jammer on p3"));
  state = rules::apply(state, Action::shoot(1), config)[0].state;
  EXPECT_EQ(state.current, 2) << "p2 is skipped";
  EXPECT_TRUE(state.players[1].skipConsumed);
}

TEST(RuleTable, HandcuffsAndJammersEachBelongToTheirModes) {
  const std::string hand = "p1=2/2[cuff,jam] p2=2/2 tube=1L1B turn=p1";
  for (const RuleConfig& config : {RuleConfig::storyRound(2), RuleConfig::doubleOrNothing(2)}) {
    EXPECT_TRUE(offers(hand, config, "use Handcuffs on p2"));
    EXPECT_FALSE(offers(hand, config, "use Jammer on p2"));
  }
  const RuleConfig table = RuleConfig::multiplayer(2, 2);
  EXPECT_FALSE(offers(hand, table, "use Handcuffs on p2"));
  EXPECT_TRUE(offers(hand, table, "use Jammer on p2"));
}

TEST(RuleTable, ARemoteTurnsTheTableForEverybodyAndNeedsThreeLivingSeats) {
  const RuleConfig config = RuleConfig::multiplayer(3, 2);
  const std::string start = "p1=2/2[rem] p2=2/2 p3=2/2 tube=0L3B turn=p1";
  ASSERT_TRUE(offers(start, config, "use Remote"));
  GameState state = rules::apply(parse(start), Action::use(Item::Remote), config)[0].state;
  std::vector<int> order;
  for (int shot = 0; shot < 3; ++shot) {
    order.push_back(state.current);
    const int target = state.current == 0 ? 1 : 0;
    state = rules::apply(state, Action::shoot(target), config)[0].state;
  }
  EXPECT_EQ(order, (std::vector<int>{0, 2, 1}));
  EXPECT_FALSE(offers("p1=2/2[rem] p2=0/2 p3=2/2 tube=0L3B turn=p1", config, "use Remote"));
}

TEST(RuleTable, EveryMultiplayerSeatUsesThePlayersPhone) {
  // With eight shells the player's phone never names the last one, and p2 is an
  // ordinary seat at a table of three.
  std::map<int, double> named;
  for (const Outcome& outcome :
       rules::apply(parse("p1=2/2 p2=2/2[phone] p3=2/2 tube=4L4B turn=p2"),
                    Action::use(Item::BurnerPhone), RuleConfig::multiplayer(3, 2))) {
    for (int at = 0; at < 8; ++at) {
      if (outcome.state.tube.knows(1, at)) named[at] += outcome.probability;
    }
  }
  ASSERT_EQ(named.size(), 6u);
  for (const auto& [at, chance] : named) {
    EXPECT_NEAR(chance, at == 6 ? 2.0 / 7.0 : 1.0 / 7.0, 1e-12) << at;
  }
}

TEST(RuleTable, TheSecondOfTwoMultiplayerSeatsUsesThePlayersPhone) {
  // With eight shells a pick of the eighth becomes the seventh.
  std::map<int, double> named;
  for (const Outcome& outcome :
       rules::apply(parse("p1=4/4 p2=4/4[phone] tube=4L4B turn=p2"), Action::use(Item::BurnerPhone),
                    RuleConfig::multiplayer(2))) {
    for (int at = 0; at < 8; ++at) {
      if (outcome.state.tube.knows(1, at)) named[at] += outcome.probability;
    }
  }
  EXPECT_NEAR(named[6], 2.0 / 7.0, 1e-12);
  EXPECT_NEAR(named[7], 0.0, 1e-12);
}

// ---------------------------------------------------------------------------
// The dealer's item scan
// ---------------------------------------------------------------------------

/// The item a pass uses, or "shot" when it fires. Every branch agrees in the
/// positions below.
std::string choice(const std::string& position, const dealer::Memory& memory,
                   const RuleConfig& config) {
  dealer::Brain brain = dealer::Brain::Endless;
  EXPECT_TRUE(dealer::brainFor(config, &brain));
  std::string chosen;
  for (const dealer::Branch& branch : dealer::step(parse(position), memory, config, brain)) {
    const bool shot = branch.action.kind == Action::Kind::Shoot;
    const std::string one = shot ? "shot" : itemToken(branch.action.item);
    if (chosen.empty()) chosen = one;
    EXPECT_EQ(one, chosen) << position;
  }
  return chosen;
}

TEST(RuleTable, EachItemOfTheScanWaitsForItsCondition) {
  // The Used when column of the table (DealerIntelligence.gd 152-201), one line
  // where the condition holds and one for each way it can fail.
  dealer::Memory live;
  live.knows = true;
  live.known = Shell::Live;
  live.target = dealer::Target::Player;
  dealer::Memory blank;
  blank.knows = true;
  blank.known = Shell::Blank;
  blank.target = dealer::Target::Self;
  dealer::Memory dosed;
  dosed.usedMedicine = true;
  const dealer::Memory fresh;
  const std::string sawLive = " known=p2:0L";
  const std::string sawBlank = " known=p2:0B";
  struct Case {
    std::string position;
    dealer::Memory memory;
    std::string choice;
  };
  const std::vector<Case> cases = {
      {"p1=2/4 p2=4/4[mg] tube=2L2B turn=p2", fresh, "mg"},
      {"p1=2/4 p2=4/4[mg] tube=2L2B turn=p2" + sawLive, live, "shot"},
      {"p1=2/4 p2=4/4[mg] tube=1L0B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=3/4[cig] tube=2L2B turn=p2", fresh, "cig"},
      {"p1=2/4 p2=3/4[cig] tube=1L0B turn=p2", fresh, "cig"},
      {"p1=2/4 p2=4/4[cig] tube=2L2B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=2/4[med] tube=2L2B turn=p2", fresh, "med"},
      {"p1=2/4 p2=4/4[med] tube=2L2B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=1/4[med] tube=2L2B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=2/4[med] tube=2L2B turn=p2", dosed, "shot"},
      {"p1=2/4 p2=2/4[med,cig] tube=2L2B turn=p2", fresh, "cig"},
      {"p1=2/4[cig] p2=2/4[med] tube=2L2B turn=p2 listcigs", fresh, "shot"},
      {"p1=2/4 p2=4/4[beer] tube=2L2B turn=p2", fresh, "beer"},
      {"p1=2/4 p2=4/4[beer] tube=2L2B turn=p2" + sawBlank, blank, "beer"},
      {"p1=2/4 p2=4/4[beer] tube=2L2B turn=p2" + sawLive, live, "shot"},
      {"p1=2/4 p2=4/4[beer] tube=0L1B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=4/4[cuff] tube=2L2B turn=p2", fresh, "cuff"},
      {"p1=2/4 p2=4/4[cuff] tube=2L2B turn=p2 cuffed=p1", fresh, "shot"},
      {"p1=2/4 p2=4/4[cuff] tube=2L2B turn=p2 skipped=p1", fresh, "shot"},
      {"p1=2/4 p2=4/4[cuff] tube=1L0B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=4/4[saw] tube=2L2B turn=p2" + sawLive, live, "saw"},
      {"p1=2/4 p2=4/4[saw] tube=2L2B turn=p2 sawed" + sawLive, live, "shot"},
      {"p1=2/4 p2=4/4[saw] tube=2L2B turn=p2" + sawBlank, blank, "shot"},
      {"p1=2/4 p2=4/4[phone] tube=2L1B turn=p2", fresh, "phone"},
      {"p1=2/4 p2=4/4[phone] tube=1L1B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=4/4[inv] tube=2L2B turn=p2" + sawBlank, blank, "inv"},
      {"p1=2/4 p2=4/4[inv] tube=2L2B turn=p2" + sawLive, live, "shot"},
      {"p1=2/4 p2=4/4[inv] tube=2L2B turn=p2", fresh, "shot"},
      // Never chosen, whatever the position.
      {"p1=2/4 p2=4/4[adr] tube=2L2B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=4/4[jam] tube=2L2B turn=p2", fresh, "shot"},
      {"p1=2/4 p2=4/4[rem] tube=2L2B turn=p2", fresh, "shot"},
  };
  for (const RuleConfig& config : {RuleConfig::storyRound(2), RuleConfig::doubleOrNothing()}) {
    for (const Case& one : cases) {
      EXPECT_EQ(choice(one.position, one.memory, config), one.choice) << one.position;
    }
  }
}

// ---------------------------------------------------------------------------
// What the solver assumes
// ---------------------------------------------------------------------------

SolveOptions noReloads() {
  SolveOptions options;
  options.reloadBudget = 0;
  return options;
}

TEST(RuleTable, PastTheReloadBudgetASeatIsWorthItsShareOfTheCharges) {
  // One blank left, so whoever is shot the tube ends with the charges as they
  // are: 3 of 4 at two seats, 3 of 6 at three.
  const SolveResult two =
      solve(parse("p1=3/4 p2=1/4 tube=0L1B turn=p1"), RuleConfig::doubleOrNothing(), noReloads());
  EXPECT_NEAR(two.value, 0.75, 1e-12);
  EXPECT_TRUE(two.budgetReached);
  EXPECT_TRUE(two.truncated);

  SolveOptions paranoid = noReloads();
  paranoid.opponent = OpponentModel::Paranoid;
  const SolveResult three =
      solve(parse("p1=3/4 p2=1/4 p3=2/4 tube=0L1B turn=p1"), RuleConfig::multiplayer(3), paranoid);
  EXPECT_NEAR(three.value, 0.5, 1e-12);
}

TEST(RuleTable, TheOtherSeatSpendsInformationItemsOnlyWhenAllowed) {
  // One charge each, 1L1B, p2 to move with a glass. Without it the round is
  // even. With it p2 shoots p1 on a live shell, and on a blank fires into
  // itself and then shoots p1 with the live one left.
  const GameState state = parse("p1=1/1 p2=1/1[mg,phone] tube=1L1B turn=p2");
  SolveOptions options = noReloads();
  const auto moves = [](const SolveResult& result) {
    std::vector<std::string> out;
    for (const ActionValue& row : result.ranked) out.push_back(row.action.describe(result.mover));
    std::sort(out.begin(), out.end());
    return out;
  };
  const SolveResult without = solve(state, RuleConfig::doubleOrNothing(1), options);
  EXPECT_NEAR(without.value, 0.5, 1e-12);
  EXPECT_EQ(moves(without), (std::vector<std::string>{"shoot p1", "shoot self"}));

  options.opponentUsesInfoItems = true;
  const SolveResult with = solve(state, RuleConfig::doubleOrNothing(1), options);
  EXPECT_NEAR(with.value, 0.0, 1e-12);
  EXPECT_EQ(moves(with), (std::vector<std::string>{"shoot p1", "shoot self", "use Burner Phone",
                                                   "use Magnifying Glass"}));
}

TEST(RuleTable, SpendingAnItemForNothingHasTwoReasons) {
  const RuleConfig config = RuleConfig::doubleOrNothing();
  const Action smoke = Action::use(Item::Cigarettes);
  const std::string four = "beer,beer,mg,mg";
  const std::string seven = four + ",saw,saw,saw";
  const GameState full = parse("p1=4/4[cig," + seven + "] p2=4/4 tube=1L1B turn=p1");
  const GameState room = parse("p1=4/4[" + seven + "] p2=4/4 tube=1L1B turn=p1");
  const GameState fits = parse("p1=4/4[" + four + "] p2=4/4 tube=1L1B turn=p1");
  const GameState thief = parse("p1=4/4[cig] p2=4/4[adr] tube=1L1B turn=p1");
  EXPECT_EQ(spendReason(thief, 0, smoke, config, 0), SpendReason::Adrenaline);
  EXPECT_EQ(spendReason(thief, 0, Action::adrenalineAlone(0), config, 0), SpendReason::None)
      << "an Adrenaline cannot be taken";
  EXPECT_EQ(spendReason(full, 0, smoke, config, 1), SpendReason::Room);
  EXPECT_EQ(spendReason(full, 0, smoke, config, 0), SpendReason::None) << "no deal is looked at";
  EXPECT_EQ(spendReason(room, 0, smoke, config, 1), SpendReason::Room)
      << "a deal of four does not fit beside seven";
  EXPECT_EQ(spendReason(fits, 0, smoke, config, 1), SpendReason::None)
      << "a deal of four fits beside four";

  EXPECT_EQ(spendReason(fits, 0, smoke, config, 1, 2), SpendReason::None)
      << "two drawn deals hold two and three items";
  EXPECT_EQ(spendReason(fits, 0, smoke, config, 1, 4), SpendReason::Room)
      << "one of four drawn deals holds five items";
  const std::string five = "p1=4/4[" + four + ",saw] p2=4/4 tube=1L1B turn=p1";
  for (const int samples : {0, 4}) {
    EXPECT_EQ(spendReason(parse(five), 0, smoke, config, 1, samples), SpendReason::Room);
    EXPECT_EQ(spendReason(parse(five + " load=5:1L1B:2"), 0, smoke, config, 1, samples),
              SpendReason::None)
        << "the fifth load dealt two items, and so does every load after it";
    EXPECT_EQ(spendReason(parse(five + " load=5:1L1B:4"), 0, smoke, config, 1, samples),
              SpendReason::Room);
  }
}

TEST(RuleTable, FromTheFifthLoadTheAnswerNamesTheItemCountThatRepeats) {
  const RuleConfig config = RuleConfig::doubleOrNothing();
  const GameState fifth = parse("p1=2/4 p2=2/4 tube=1L1B turn=p1 load=5:1L1B:2");
  for (const int samples : {0, 4}) {
    SolveOptions options;
    options.reloadBudget = 1;
    options.dealSamples = samples;
    const std::string text = solve(fifth, config, options).assumptions;
    EXPECT_NE(text.find(", 2 items dealt per load,"), std::string::npos) << text;
    EXPECT_EQ(text.find("2 to 5"), std::string::npos) << text;
    EXPECT_EQ(text.find("spread evenly"), std::string::npos) << text;
  }
}

TEST(RuleTable, TheAnswerNamesItsApproximationsInTheDocumentedOrder) {
  // Entries 1 to 7. Entry 5 belongs to the minimising opponent and entry 7 to
  // the dealer above a heal floor of two.
  const std::string one = "looks through 2 reloads and scores a round still going";
  const std::string two = "a reload deals each seat one fixed set of items";
  const std::string three = "every reload deals the same number of items";
  const std::string four = "a choice does not infer a shell's type";
  const std::string five = "at most 4 shells that only another seat has looked at";
  const std::string six = "picks evenly between moves it cannot tell apart";
  const std::string seven = "a failed Expired Medicine always costs it a charge";
  const auto inOrder = [](const std::string& text, const std::vector<std::string>& parts) {
    std::size_t from = 0;
    for (const std::string& part : parts) {
      const std::size_t at = text.find(part, from);
      EXPECT_NE(at, std::string::npos) << part << "\nafter position " << from << " of: " << text;
      if (at == std::string::npos) return;
      from = at + part.size();
    }
  };
  RuleConfig config = RuleConfig::doubleOrNothing();
  SolveOptions options;
  const std::string minimising = describeAssumptions(config, options);
  inOrder(minimising, {one, two, three, four, five, six});
  EXPECT_EQ(minimising.find(seven), std::string::npos);

  config.healFloor = 3;
  options.opponent = OpponentModel::Dealer;
  const std::string scripted = describeAssumptions(config, options);
  inOrder(scripted, {one, two, three, four, six, seven});
  EXPECT_EQ(scripted.find("treated as seen by nobody"), std::string::npos);
}

}  // namespace
}  // namespace bsr
