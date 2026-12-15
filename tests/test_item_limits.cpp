/// The game's own item counts: the most copies of each type a seat is dealt,
/// the count each deal reads, how a steal moves that count away from the hand,
/// and the Double or Nothing loads that repeat the fifth. Line numbers refer to
/// the scripts of the build named in docs/RULES.md.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <tuple>
#include <vector>

#include "engine/Dealer.h"
#include "engine/Notation.h"
#include "engine/Position.h"
#include "engine/Rules.h"
#include "engine/Table.h"

namespace bsr {
namespace {

GameState parse(const std::string& text) {
  GameState state;
  std::string error;
  EXPECT_TRUE(notation::parse(text, &state, &error)) << error << " in: " << text;
  return state;
}

std::string printed(const std::string& text) {
  return notation::print(parse(text));
}

/// The limits Double or Nothing sets (EndlessMode.gd 24-25), written out again
/// here so that the test does not lean on the code it checks.
std::map<Item, int> doubleOrNothingLimits() {
  return {{Item::HandSaw, 3},     {Item::MagnifyingGlass, 3}, {Item::Beer, 2},
          {Item::Cigarettes, 1},  {Item::Handcuffs, 1},       {Item::ExpiredMedicine, 1},
          {Item::BurnerPhone, 1}, {Item::Adrenaline, 2},      {Item::Inverter, 8}};
}

/// The limits story mode sets (RoundManager.gd 137-139).
std::map<Item, int> storyLimits() {
  return {{Item::HandSaw, 8},
          {Item::MagnifyingGlass, 8},
          {Item::Beer, 8},
          {Item::Cigarettes, 2},
          {Item::Handcuffs, 8}};
}

/// Whether every seat's count of every type, held copies plus the gap a steal
/// left, is within `limits`.
bool withinLimits(const GameState& state, const std::map<Item, int>& limits) {
  for (int seat = 0; seat < 2; ++seat) {
    for (const auto& [item, cap] : limits) {
      if (state.tally(seat, item) > cap) return false;
    }
  }
  return true;
}

TEST(ItemLimits, EachRuleSetCarriesTheLimitsItsScriptSets) {
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  for (const auto& [item, cap] : doubleOrNothingLimits()) {
    EXPECT_EQ(don.itemCaps[itemIndex(item)], cap) << itemToken(item);
  }
  EXPECT_EQ(don.itemCaps[itemIndex(Item::Jammer)], 0);
  EXPECT_EQ(don.itemCaps[itemIndex(Item::Remote)], 0);
  for (int stage = 1; stage <= 3; ++stage) {
    const RuleConfig story = RuleConfig::storyRound(stage);
    for (const auto& [item, cap] : storyLimits()) {
      EXPECT_EQ(story.itemCaps[itemIndex(item)], cap) << itemToken(item);
    }
  }
  const RuleConfig party = RuleConfig::multiplayer(4);
  for (int i = 0; i < kItemCount; ++i) EXPECT_EQ(party.itemCaps[i], 0);
}

TEST(ItemLimits, ATypeAtItsLimitLeavesThePool) {
  // A seat is dealt a type only while its count is below the limit
  // (ItemManager.gd 229-232 for p1, 352-355 for the dealer).
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=4/4[cig,cuff,beer] p2=4/4[beer,beer,adr,adr] tube=1L1B");
  const std::vector<Item> p1 = rules::dealPool(state, 0, don, false);
  EXPECT_EQ(std::count(p1.begin(), p1.end(), Item::Cigarettes), 0);
  EXPECT_EQ(std::count(p1.begin(), p1.end(), Item::Handcuffs), 0);
  EXPECT_EQ(std::count(p1.begin(), p1.end(), Item::Beer), 1);
  EXPECT_EQ(p1.size(), 7u);
  const std::vector<Item> p2 = rules::dealPool(state, 1, don, false);
  EXPECT_EQ(std::count(p2.begin(), p2.end(), Item::Beer), 0);
  EXPECT_EQ(std::count(p2.begin(), p2.end(), Item::Adrenaline), 0);
  EXPECT_EQ(std::count(p2.begin(), p2.end(), Item::Cigarettes), 1);
  // Story mode deals a second Cigarettes but not a third.
  const RuleConfig story = RuleConfig::storyRound(3);
  const std::vector<Item> one =
      rules::dealPool(parse("p1=5/5[cig] p2=5/5 tube=1L1B"), 0, story, false);
  EXPECT_EQ(std::count(one.begin(), one.end(), Item::Cigarettes), 1);
  const std::vector<Item> two =
      rules::dealPool(parse("p1=5/5[cig,cig] p2=5/5 tube=1L1B"), 0, story, false);
  EXPECT_EQ(std::count(two.begin(), two.end(), Item::Cigarettes), 0);
  // The first load at two charges deals no Hand Saw (ItemManager.gd 235-236).
  const std::vector<Item> noSaw = rules::dealPool(parse("p1=2/2 p2=2/2 tube=1L1B"), 0, don, true);
  EXPECT_EQ(std::count(noSaw.begin(), noSaw.end(), Item::HandSaw), 0);
}

TEST(ItemLimits, PlayersStealLowersItsOwnCount) {
  // p1 spends its Adrenaline and takes one off the dealer's count of the item
  // (ItemInteraction.gd 97-101), then uses the item through its own count,
  // which it never raised (ItemInteraction.gd 102-111).
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=2/2[adr,cig] p2=2/2[cig] tube=1L1B turn=p1");
  const std::vector<Outcome> out = rules::apply(state, Action::steal(1, Item::Cigarettes, 1), don);
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(notation::print(out[0].state),
            printed("p1=2/2[cig] p2=2/2 tube=1L1B turn=p1 tally=p1:cig-1"));
  // Its count of Cigarettes is now zero although it holds one, so a deal may
  // hand it a second.
  EXPECT_EQ(out[0].state.tally(0, Item::Cigarettes), 0);
  const std::vector<Item> pool = rules::dealPool(out[0].state, 0, don, false);
  EXPECT_EQ(std::count(pool.begin(), pool.end(), Item::Cigarettes), 1);
}

TEST(ItemLimits, TheDealersStealKeepsItsAdrenalineCountedAndRaisesTheVictims) {
  // The dealer takes one off its own count of the item it wants and none off
  // its Adrenaline (DealerIntelligence.gd 237-258). The loop that takes the
  // item from p1 stops after its first entry, the Hand Saw, so p1's count
  // falls only for a Hand Saw (HandManager.gd 79-82).
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  const std::vector<Outcome> cigs = rules::apply(parse("p1=2/2[cig] p2=2/2[adr] tube=1L1B turn=p2"),
                                                 Action::steal(0, Item::Cigarettes, 0), don);
  ASSERT_EQ(cigs.size(), 1u);
  const GameState& after = cigs[0].state;
  EXPECT_EQ(notation::print(after),
            printed("p1=2/2 p2=2/2 tube=1L1B turn=p2 tally=p1:cig+1 tally=p2:cig-1,adr+1"));
  // p1 holds no Cigarettes and is still counted as holding one, so no deal
  // hands it any until a reset.
  const std::vector<Item> p1 = rules::dealPool(after, 0, don, false);
  EXPECT_EQ(std::count(p1.begin(), p1.end(), Item::Cigarettes), 0);

  const std::vector<Outcome> saw = rules::apply(parse("p1=2/2[saw] p2=2/2[adr] tube=1L1B turn=p2"),
                                                Action::steal(0, Item::HandSaw, 0), don);
  ASSERT_EQ(saw.size(), 1u);
  EXPECT_EQ(notation::print(saw[0].state),
            printed("p1=2/2 p2=2/2 tube=1L1B turn=p2 sawed tally=p2:saw-1,adr+1"));

  // Two steals leave the dealer counted as holding two Adrenaline with none
  // in hand, so no deal hands it another.
  GameState twice = parse("p1=2/2[cig,beer] p2=2/2[adr,adr] tube=1L2B turn=p2");
  twice = rules::apply(twice, Action::steal(0, Item::Cigarettes, 0), don)[0].state;
  for (const Outcome& next : rules::apply(twice, Action::steal(0, Item::Beer, 0), don)) {
    EXPECT_EQ(next.state.tally(1, Item::Adrenaline), 2);
    const std::vector<Item> p2 = rules::dealPool(next.state, 1, don, false);
    EXPECT_EQ(std::count(p2.begin(), p2.end(), Item::Adrenaline), 0);
  }
}

TEST(ItemLimits, TheScriptedDealersStealMovesTheCountsOnEveryPath) {
  // A stolen Burner Phone is paid for outside the shared rules; the counts
  // move the same way.
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=4/4[phone] p2=4/4[adr] tube=2L2B turn=p2");
  const std::vector<dealer::Branch> branches =
      dealer::step(state, dealer::Memory{}, don, dealer::Brain::Endless);
  ASSERT_FALSE(branches.empty());
  for (const dealer::Branch& branch : branches) {
    ASSERT_TRUE(branch.stolen);
    EXPECT_EQ(branch.state.tallyGap[0][itemIndex(Item::BurnerPhone)], 1);
    EXPECT_EQ(branch.state.tallyGap[1][itemIndex(Item::BurnerPhone)], -1);
    EXPECT_EQ(branch.state.tallyGap[1][itemIndex(Item::Adrenaline)], 1);
  }
}

TEST(ItemLimits, MultiplayerKeepsNoCounts) {
  const RuleConfig party = RuleConfig::multiplayer(2);
  const std::vector<Outcome> out = rules::apply(parse("p1=2/2[adr] p2=2/2[cig] tube=1L1B turn=p1"),
                                                Action::steal(1, Item::Cigarettes, 1), party);
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0].state.tallyGap, GameState{}.tallyGap);
}

/// The engine's own draw of an integer, written out again here.
int uniformInt(std::mt19937* rng, int lo, int hi) {
  if (lo == hi) return lo;
  const std::uint64_t range = static_cast<std::uint64_t>(hi - lo) + 1;
  const std::uint64_t span = std::uint64_t{1} << 32;
  const std::uint64_t limit = span - span % range;
  std::uint64_t x = (*rng)();
  while (x >= limit) x = (*rng)();
  return lo + static_cast<int>(x % range);
}

/// A Double or Nothing table's first deal for `seed`, drawn again here: the
/// charges, the shells, the item count, then each seat's items one at a time,
/// each from the pool less every type the seat has reached the limit of.
std::array<std::vector<Item>, 2> firstDeal(std::uint32_t seed) {
  std::mt19937 rng(seed);
  const int charges = uniformInt(&rng, 2, 4);
  uniformInt(&rng, 2, kMaxShells);
  const int count = uniformInt(&rng, 2, 5);
  const std::vector<Item> order = {Item::MagnifyingGlass, Item::Beer,     Item::Cigarettes,
                                   Item::Handcuffs,       Item::HandSaw,  Item::BurnerPhone,
                                   Item::Adrenaline,      Item::Inverter, Item::ExpiredMedicine};
  const std::map<Item, int> limits = doubleOrNothingLimits();
  std::array<std::vector<Item>, 2> hands;
  for (std::vector<Item>& hand : hands) {
    for (int i = 0; i < count; ++i) {
      std::vector<Item> open;
      for (Item item : order) {
        if (item == Item::HandSaw && charges == 2) continue;
        if (std::count(hand.begin(), hand.end(), item) < limits.at(item)) open.push_back(item);
      }
      hand.push_back(
          open[static_cast<std::size_t>(uniformInt(&rng, 0, static_cast<int>(open.size()) - 1))]);
    }
  }
  return hands;
}

TEST(ItemLimits, TheTableDealsEachItemFromTheTypesBelowTheirLimit) {
  int bound = 0;
  for (std::uint32_t seed = 1; seed <= 400; ++seed) {
    TableOptions options;
    options.config = RuleConfig::doubleOrNothing(0);
    options.seed = seed;
    Table table(options);
    table.load();
    const std::array<std::vector<Item>, 2> expected = firstDeal(seed);
    for (int seat = 0; seat < 2; ++seat) {
      const Hand& hand = table.state().players[seat].hand;
      const std::vector<Item> got(hand.at.begin(), hand.at.begin() + hand.size());
      EXPECT_EQ(got, expected[static_cast<std::size_t>(seat)]) << "seed " << seed;
      for (Item item : got) {
        if (std::count(got.begin(), got.end(), item) == doubleOrNothingLimits().at(item)) {
          ++bound;
        }
      }
    }
    EXPECT_TRUE(withinLimits(table.state(), doubleOrNothingLimits())) << "seed " << seed;
  }
  // The limits are reached often enough in four hundred deals that the check
  // above means something.
  EXPECT_GT(bound, 100);
}

TEST(ItemLimits, ACountAStealLeftStopsTheTableDealingThatType) {
  // p1 holds no Cigarettes but is counted as holding one: across many seeds a
  // load never deals it any, while the dealer, counted at none, gets some.
  int dealerCigs = 0;
  for (std::uint32_t seed = 1; seed <= 200; ++seed) {
    Position position;
    position.state = parse("p1=4/4 p2=4/4 tube=0L0B tally=p1:cig+1");
    TableOptions options;
    options.config = RuleConfig::doubleOrNothing(4);
    options.seed = seed;
    Table table(options);
    std::string error;
    ASSERT_TRUE(Table::fromPosition(position, options, &table, &error)) << error;
    table.load();
    EXPECT_EQ(table.state().players[0].hand.count(Item::Cigarettes), 0) << "seed " << seed;
    dealerCigs += table.state().players[1].hand.count(Item::Cigarettes);
  }
  EXPECT_GT(dealerCigs, 0);
}

TEST(FifthLoad, EveryLoadAfterTheFifthRepeatsIt) {
  // A round draws five entries as it begins and keeps dealing the fifth once
  // it gets there (RoundManager.gd 142-157, 161, 197).
  for (std::uint32_t seed = 1; seed <= 50; ++seed) {
    Position fourth;
    fourth.state = parse("p1=4/4 p2=4/4 tube=0L0B load=4");
    TableOptions options;
    options.config = RuleConfig::doubleOrNothing(4);
    options.seed = seed;
    Table table(options);
    std::string error;
    ASSERT_TRUE(Table::fromPosition(fourth, options, &table, &error)) << error;
    table.load();
    const GameState fifth = table.state();
    EXPECT_EQ(fifth.load, 5);
    EXPECT_EQ(fifth.fifthLive, fifth.tube.live);
    EXPECT_EQ(fifth.fifthBlank, fifth.tube.blank);
    EXPECT_EQ(fifth.fifthItems, table.log().back().dealt);

    // Empty the tube and load again, from another seed: the same shells and
    // the same number of items for each seat.
    Position emptied;
    emptied.state = fifth;
    emptied.state.tube = Tube{};
    for (int seat = 0; seat < 2; ++seat) emptied.state.players[seat].hand = Hand{};
    options.seed = seed + 1000;
    Table again(options);
    ASSERT_TRUE(Table::fromPosition(emptied, options, &again, &error)) << error;
    again.load();
    EXPECT_EQ(again.state().tube.live, fifth.tube.live) << "seed " << seed;
    EXPECT_EQ(again.state().tube.blank, fifth.tube.blank) << "seed " << seed;
    EXPECT_EQ(again.log().back().dealt, fifth.fifthItems) << "seed " << seed;
    EXPECT_EQ(again.state().players[0].hand.size(), fifth.fifthItems) << "seed " << seed;
    EXPECT_EQ(again.state().load, 5);
  }
}

TEST(FifthLoad, TheSolversReloadKnowsTheRepeat) {
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  // From the fifth load on, the next load is known.
  const GameState fifth = parse("p1=4/4 p2=4/4 tube=0L0B load=5:2L3B:3");
  const auto loads = rules::nextLoads(fifth, don);
  ASSERT_EQ(loads.size(), 1u);
  EXPECT_EQ(std::get<0>(loads[0]), 2);
  EXPECT_EQ(std::get<1>(loads[0]), 3);
  EXPECT_DOUBLE_EQ(std::get<2>(loads[0]), 1.0);
  const std::vector<Outcome> spread = rules::reloadOutcomes(fifth, don, true);
  ASSERT_EQ(spread.size(), 1u);
  EXPECT_EQ(spread[0].state.players[0].hand.size(), 3);
  EXPECT_EQ(spread[0].state.load, 5);
  const std::vector<Outcome> sampled = rules::sampledReloadOutcomes(fifth, don, 8, 7);
  ASSERT_EQ(sampled.size(), 8u);
  for (const Outcome& branch : sampled) {
    EXPECT_EQ(branch.state.tube.live, 2);
    EXPECT_EQ(branch.state.tube.blank, 3);
    EXPECT_EQ(branch.state.players[1].hand.size(), 3);
  }
  // Before it, every composition is open, and the next load becomes the fifth.
  const GameState fourth = parse("p1=4/4 p2=4/4 tube=0L0B load=4");
  const std::vector<Outcome> next = rules::reloadOutcomes(fourth, don, true);
  ASSERT_EQ(next.size(), don.loadTable.size());
  for (const Outcome& branch : next) {
    EXPECT_EQ(branch.state.load, 5);
    EXPECT_EQ(branch.state.fifthLive, branch.state.tube.live);
    EXPECT_EQ(branch.state.fifthItems, don.itemsDealtPerLoad());
  }
  // A position that does not name its load is not counted, and story mode
  // repeats nothing.
  EXPECT_EQ(rules::reloadOutcomes(parse("p1=4/4 p2=4/4 tube=0L0B"), don, true)[0].state.load, 0);
  EXPECT_GT(rules::nextLoads(fifth, RuleConfig::storyRound(3)).size(), 1u);
}

TEST(ItemLimits, TheSolversDealsPassOverATypeAtItsLimit) {
  // The spread deals p1 from the start of the pool and passes over the
  // Cigarettes and Handcuffs it already holds.
  const RuleConfig don = RuleConfig::doubleOrNothing(4);
  const GameState state = parse("p1=4/4[cig,cuff] p2=4/4 tube=0L0B");
  const std::vector<Outcome> spread = rules::reloadOutcomes(state, don, true);
  ASSERT_FALSE(spread.empty());
  const Hand& hand = spread[0].state.players[0].hand;
  const std::vector<Item> got(hand.at.begin(), hand.at.begin() + hand.size());
  EXPECT_EQ(got, (std::vector<Item>{Item::Cigarettes, Item::Handcuffs, Item::MagnifyingGlass,
                                    Item::Beer, Item::HandSaw, Item::BurnerPhone}));
  // Every sampled deal keeps every count within its limit.
  const GameState loaded =
      parse("p1=4/4[cig,beer,mg,mg] p2=4/4[adr,saw,saw] tube=0L0B tally=p2:adr+1");
  for (const Outcome& branch : rules::sampledReloadOutcomes(loaded, don, 64, 11)) {
    EXPECT_TRUE(withinLimits(branch.state, doubleOrNothingLimits()))
        << notation::print(branch.state);
  }
}

TEST(Notation, LoadAndTallyRoundTrip) {
  for (const char* text : {"p1=4/4 p2=4/4 tube=2L2B load=3",
                           "p1=4/4[cig] p2=4/4 tube=2L2B load=5:2L3B:4 tally=p1:cig-1",
                           "p1=4/4 p2=4/4 tube=2L2B tally=p1:beer+1 tally=p2:beer-1,adr+1"}) {
    const std::string once = printed(text);
    EXPECT_EQ(printed(once), once) << text;
    EXPECT_EQ(parse(once), parse(text)) << text;
  }
  const GameState state = parse("p1=4/4 p2=4/4 tube=2L2B load=5:2L3B:4 tally=p2:adr+2");
  EXPECT_EQ(state.load, 5);
  EXPECT_EQ(state.fifthLive, 2);
  EXPECT_EQ(state.fifthBlank, 3);
  EXPECT_EQ(state.fifthItems, 4);
  EXPECT_EQ(state.tally(1, Item::Adrenaline), 2);
  for (const char* bad :
       {"p1=4/4 p2=4/4 tube=2L2B load=6", "p1=4/4 p2=4/4 tube=2L2B load=3:2L3B:4",
        "p1=4/4 p2=4/4 tube=2L2B load=5", "p1=4/4 p2=4/4 tube=2L2B load=5:0L3B:4",
        "p1=4/4 p2=4/4 p3=4/4 tube=2L2B tally=p1:cig-1", "p1=4/4 p2=4/4 tube=2L2B tally=p1:cig",
        "p1=4/4 p2=4/4 tube=2L2B tally=p1:cig-1 tally=p1:beer+1",
        "p1=4/4 p2=4/4 tube=2L2B tally=p1:cig-1,cig+1"}) {
    GameState out;
    std::string error;
    EXPECT_FALSE(notation::parse(bad, &out, &error)) << bad;
  }
}

}  // namespace
}  // namespace bsr
