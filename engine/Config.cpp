#include "engine/Config.h"

#include <sstream>
#include <utility>

namespace bsr {
namespace {

std::vector<Item> basePool() {
  return {Item::MagnifyingGlass, Item::Beer, Item::Cigarettes, Item::Handcuffs, Item::HandSaw};
}

std::vector<Item> doubleOrNothingPool() {
  std::vector<Item> pool = basePool();
  pool.push_back(Item::BurnerPhone);
  pool.push_back(Item::Adrenaline);
  pool.push_back(Item::Inverter);
  pool.push_back(Item::ExpiredMedicine);
  return pool;
}

std::vector<Item> multiplayerPool() {
  // The nine minus Handcuffs, plus Jammer and Remote.
  std::vector<Item> pool;
  for (Item item : doubleOrNothingPool()) {
    if (item == Item::Handcuffs) continue;
    pool.push_back(item);
  }
  pool.push_back(Item::Jammer);
  pool.push_back(Item::Remote);
  return pool;
}

const char* reloadTurnName(ReloadTurn turn) {
  switch (turn) {
    case ReloadTurn::KeepCurrent:
      return "the seat to move keeps the turn";
    case ReloadTurn::PlayerFirst:
      return "seat 1 acts first";
    case ReloadTurn::DealerFirst:
      return "seat 2 acts first";
  }
  return "";
}

}  // namespace

std::uint8_t RuleConfig::itemsDealtPerLoad() const {
  const int low = itemsPerLoad;
  const int high = itemsPerLoadMax < itemsPerLoad ? itemsPerLoad : itemsPerLoadMax;
  return static_cast<std::uint8_t>((low + high + 1) / 2);
}

RuleConfig RuleConfig::storyRound(int round) {
  RuleConfig config;
  config.mode = Mode::Story;
  // Two charges in stage 1 and four in each of stages 2 and 3. Stage 3 carries
  // two faded charges past its four, and the pair is worth exactly one more hit
  // that no item can heal, so the stage is five charges with a heal floor of
  // two. See the faded charges row in docs/RULES.md.
  config.charges = round <= 1 ? 2 : (round == 2 ? 4 : 5);
  config.healFloor = round >= 3 ? 2 : 1;
  config.itemPool = round <= 1 ? std::vector<Item>{} : basePool();
  // Stage 1 deals nothing, stage 2 deals two per load and stage 3 deals four,
  // as the stage data sets. The stages' fixed loads are not followed here
  // (docs/RULES.md, Scene data and known differences, entry 2).
  config.itemsPerLoad = round <= 1 ? 0 : (round == 2 ? 2 : 4);
  config.itemsPerLoadMax = config.itemsPerLoad;
  // Story mode deals at most two Cigarettes to a seat and eight of each other
  // base type, which a seat's eight places already bound (RoundManager.gd
  // 137-139, ItemManager.gd 229-232, 352-355).
  config.itemCaps[itemIndex(Item::MagnifyingGlass)] = 8;
  config.itemCaps[itemIndex(Item::Beer)] = 8;
  config.itemCaps[itemIndex(Item::Cigarettes)] = 2;
  config.itemCaps[itemIndex(Item::Handcuffs)] = 8;
  config.itemCaps[itemIndex(Item::HandSaw)] = 8;
  config.reloadTurn = ReloadTurn::PlayerFirst;
  config.sawSurvivesReload = true;
  return config;
}

RuleConfig RuleConfig::doubleOrNothing(std::uint8_t charges) {
  RuleConfig config;
  config.mode = Mode::DoubleOrNothing;
  config.charges = charges;
  config.itemPool = doubleOrNothingPool();
  // The count is drawn from 2 to 5 at every load (RoundManager.gd 154).
  config.itemsPerLoad = 2;
  config.itemsPerLoadMax = 5;
  // The game draws a total of 2 to 8 shells and loads half of them live,
  // rounded down and at least one (RoundManager.gd 148-152), which gives these
  // seven loads, each with chance one in seven. Each load is made from two
  // std::uint8_t values, so that std::pair converts nothing.
  const auto load = [](std::uint8_t live, std::uint8_t blank) { return std::pair{live, blank}; };
  config.loadTable = {load(1, 1), load(1, 2), load(2, 2), load(2, 3),
                      load(3, 3), load(3, 4), load(4, 4)};
  // A round's loads come from five entries drawn as it begins; every load
  // after the fifth deals the fifth entry again (RoundManager.gd 142-157, 161,
  // 197).
  config.repeatFifthLoad = true;
  // The most copies of each type one seat is dealt (EndlessMode.gd 24-25,
  // ItemManager.gd 229-232, 352-355).
  config.itemCaps[itemIndex(Item::HandSaw)] = 3;
  config.itemCaps[itemIndex(Item::MagnifyingGlass)] = 3;
  config.itemCaps[itemIndex(Item::Beer)] = 2;
  config.itemCaps[itemIndex(Item::Cigarettes)] = 1;
  config.itemCaps[itemIndex(Item::Handcuffs)] = 1;
  config.itemCaps[itemIndex(Item::ExpiredMedicine)] = 1;
  config.itemCaps[itemIndex(Item::BurnerPhone)] = 1;
  config.itemCaps[itemIndex(Item::Adrenaline)] = 2;
  config.itemCaps[itemIndex(Item::Inverter)] = 8;
  config.reloadTurn = ReloadTurn::PlayerFirst;
  config.sawSurvivesReload = true;
  return config;
}

RuleConfig RuleConfig::multiplayer(std::uint8_t /*players*/, std::uint8_t charges) {
  RuleConfig config;
  config.mode = Mode::Multiplayer;
  config.charges = charges;
  config.itemPool = multiplayerPool();
  // Nothing sourced covers the multiplayer deal, so it stays at the story size.
  config.itemsPerLoad = 2;
  config.itemsPerLoadMax = 2;
  config.reloadTurn = ReloadTurn::KeepCurrent;
  config.dealerSeatBlankKeepsSaw = false;
  return config;
}

std::string RuleConfig::describe() const {
  std::ostringstream out;
  switch (mode) {
    case Mode::Story:
      out << "story mode";
      break;
    case Mode::DoubleOrNothing:
      out << "double or nothing";
      break;
    case Mode::Multiplayer:
      out << "multiplayer";
      break;
  }
  out << ", " << static_cast<int>(charges) << " charges";
  if (healFloor > 1) {
    out << " (healing does nothing to a seat on " << static_cast<int>(healFloor) - 1
        << " or fewer)";
  }
  out << ", ";
  if (itemsPerLoadMax > itemsPerLoad) {
    out << static_cast<int>(itemsPerLoad) << " to " << static_cast<int>(itemsPerLoadMax)
        << " items dealt per load, modelled at " << static_cast<int>(itemsDealtPerLoad());
  } else {
    out << static_cast<int>(itemsPerLoad) << " items dealt per load";
  }
  out << ", after a reload " << reloadTurnName(reloadTurn);
  out << ", a sawed barrel " << (sawSurvivesReload ? "survives" : "does not survive")
      << " a reload";
  if (reloadClearsCuffs) out << ", a reload clears handcuffs";
  if (itemLimit != 8) {
    out << ", a seat holds at most " << static_cast<int>(itemLimit)
        << (itemLimit == 1 ? " item" : " items");
  }
  if (medicineHeal != 2 || medicineSuccess != 0.5) {
    out << ", Expired Medicine gives back " << static_cast<int>(medicineHeal)
        << " with probability " << medicineSuccess;
  }
  return out.str();
}

}  // namespace bsr
