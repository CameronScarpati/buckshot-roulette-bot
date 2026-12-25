#include "solver/Solver.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <unordered_map>

#include "engine/Dealer.h"

namespace bsr {
namespace {

/// The scripted dealer's seat (p2), the only seat its memory and item list
/// describe.
constexpr int kDealerSeat = 1;

struct MemoKey {
  GameState state;
  int reloadsLeft;
  bool operator==(const MemoKey& other) const {
    return reloadsLeft == other.reloadsLeft && state == other.state;
  }
};

struct MemoHash {
  std::size_t operator()(const MemoKey& key) const noexcept {
    std::size_t h = std::hash<GameState>{}(key.state);
    h ^=
        static_cast<std::size_t>(key.reloadsLeft) * static_cast<std::size_t>(0x9e3779b97f4a7c15ULL);
    return h;
  }
};

/// A position part of the way through a dealer turn. The memory is part of the
/// key because two passes that reach the same position with different memories
/// go on to play differently.
struct DealerKey {
  GameState state;
  dealer::Memory memory;
  int reloadsLeft;
  bool operator==(const DealerKey& other) const {
    return reloadsLeft == other.reloadsLeft && memory == other.memory && state == other.state;
  }
};

struct DealerHash {
  std::size_t operator()(const DealerKey& key) const noexcept {
    std::size_t h = MemoHash{}(MemoKey{key.state, key.reloadsLeft});
    const dealer::Memory& memory = key.memory;
    const std::size_t packed =
        (memory.knows ? 1u : 0u) | static_cast<std::size_t>(memory.known) << 1u |
        static_cast<std::size_t>(memory.target) << 3u | (memory.usedMedicine ? 1u : 0u) << 5u |
        (memory.believed ? 1u : 0u) << 6u;
    h ^= packed + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
  }
};

/// Value used when the search runs out of reload budget. Stated rather than
/// hidden: the round is treated as decided by charges in hand, which is the
/// least committal assumption available at that boundary. Every result that
/// touches it is reported as truncated.
double boundaryValue(const GameState& state, int seat) {
  int mine = state.players[seat].hp;
  int total = 0;
  for (int i = 0; i < state.playerCount; ++i) total += state.players[i].hp;
  if (total <= 0) return 0.0;
  return static_cast<double>(mine) / static_cast<double>(total);
}

/// True when the tube holds a shell that has been pinned down but that `seat`
/// has not seen. That is exactly the case where a seat must not be allowed to
/// choose as though it could see it.
bool hasHiddenShell(const GameState& state, int seat) {
  const int shells = std::min<int>(state.tube.size(), kMaxShells);
  for (int i = 0; i < shells; ++i) {
    if (state.tube.truth[i] != Shell::Unknown && !state.tube.knows(seat, i)) return true;
  }
  return false;
}

/// The position as `seat` sees it: every shell it has not observed goes back
/// into the unresolved pool, where it is exchangeable again, and a chamber
/// flipped after somebody else pinned it down is a pending flip of a draw from
/// the counts before it, since the flip showed this seat nothing.
GameState blindedTo(const GameState& state, int seat) {
  GameState blind = state;
  blind.tube.unflipFor(seat);
  const int shells = std::min<int>(blind.tube.size(), kMaxShells);
  for (int i = 0; i < shells; ++i) {
    if (blind.tube.knows(seat, i)) continue;
    blind.tube.truth[i] = Shell::Unknown;
    blind.tube.knownBy[i] = 0;
  }
  return blind;
}

/// Positions that somebody other than `seat` has pinned down and `seat` has
/// not. These are the shells an opponent has looked at. The advised seat cannot
/// read them, and forgetting that they were read is a different mistake from
/// reading them: an opponent that has looked plays better than one that has
/// not, whichever way the shell fell.
std::vector<int> foreignKnown(const GameState& state, int seat) {
  std::vector<int> positions;
  const int shells = std::min<int>(state.tube.size(), kMaxShells);
  for (int i = 0; i < shells; ++i) {
    if (state.tube.truth[i] == Shell::Unknown) continue;
    if (state.tube.knows(seat, i)) continue;
    // A position nobody can name is a modelling artefact, not knowledge, and
    // blinding already puts it back in the pool.
    const std::uint8_t others = static_cast<std::uint8_t>(state.tube.knownBy[i] & ~(1u << seat));
    if (others == 0) continue;
    positions.push_back(i);
  }
  return positions;
}

struct KnowledgeBranch {
  double probability = 1.0;
  GameState state;
};

/// The position as `seat` sees it, split into the ways the shells an opponent
/// has looked at could have fallen.
///
/// Every such position goes back into the unresolved pool as far as this seat
/// is concerned, so the branch weights are draws without replacement from that
/// pool; within a branch the position is pinned again and still carries the
/// observers who saw it, so the seats that looked go on playing as though they
/// know, because they do. One branch with probability one comes back when
/// nobody else has looked at anything, which is the ordinary case.
///
/// `reads` adds the shells that phone reads this seat never saw the result of
/// named, one way they could have fallen: such a shell is drawn the same way,
/// with the reading seats among its observers. A shell this seat has seen
/// itself is not drawn again; the reading seats simply see it too.
///
/// `counted` gets how many shells there are to draw. Past `limit` none of
/// them is drawn and `dropped` is set.
std::vector<KnowledgeBranch> knowledgeBranches(const GameState& state, int seat, int limit,
                                               const ReadExpansion& reads, int* counted,
                                               bool* dropped) {
  GameState blind = blindedTo(state, seat);
  const int shells = std::min<int>(state.tube.size(), kMaxShells);
  std::vector<int> positions = foreignKnown(state, seat);
  for (int i = 0; i < shells; ++i) {
    const std::uint8_t readers = reads.extraObservers[static_cast<std::size_t>(i)];
    if (readers == 0) continue;
    if (state.tube.knows(seat, i)) {
      blind.tube.knownBy[i] = static_cast<std::uint8_t>(blind.tube.knownBy[i] | readers);
    } else {
      positions.push_back(i);
    }
  }
  std::sort(positions.begin(), positions.end());
  positions.erase(std::unique(positions.begin(), positions.end()), positions.end());

  *counted = static_cast<int>(positions.size());
  *dropped = false;
  if (*counted > std::max(0, limit)) {
    *dropped = true;
    positions.clear();
  }
  std::vector<KnowledgeBranch> branches;
  if (positions.empty()) {
    branches.push_back(KnowledgeBranch{1.0, blind});
    return branches;
  }

  const int n = static_cast<int>(positions.size());
  const int poolLive = blind.tube.unresolvedLive();
  const int poolBlank = blind.tube.unresolvedBlank();
  for (unsigned int assignment = 0; assignment < (1u << n); ++assignment) {
    double probability = 1.0;
    int live = poolLive;
    int blanks = poolBlank;
    for (int j = 0; j < n; ++j) {
      const int left = live + blanks;
      if (left <= 0) {
        probability = 0.0;
        break;
      }
      if (((assignment >> j) & 1u) != 0u) {
        probability *= static_cast<double>(live) / static_cast<double>(left);
        --live;
      } else {
        probability *= static_cast<double>(blanks) / static_cast<double>(left);
        --blanks;
      }
    }
    if (probability <= 0.0) continue;

    KnowledgeBranch branch;
    branch.probability = probability;
    branch.state = blind;
    bool chamberDrawn = false;
    Shell chamberShell = Shell::Unknown;
    std::uint8_t chamberObservers = 0;
    for (std::size_t j = 0; j < positions.size(); ++j) {
      const int offset = positions[j];
      const Shell drawn = ((assignment >> j) & 1u) != 0u ? Shell::Live : Shell::Blank;
      const std::uint8_t observers =
          static_cast<std::uint8_t>((state.tube.knownBy[offset] & ~(1u << seat)) |
                                    reads.extraObservers[static_cast<std::size_t>(offset)]);
      if (offset == 0) {
        // The chamber goes last: pinning it down can move the public counts
        // when an inversion is pending, and the other offsets were weighted off
        // the counts as they stand.
        chamberDrawn = true;
        chamberShell = drawn;
        chamberObservers = observers;
        continue;
      }
      branch.state.tube.resolve(offset, drawn, observers);
    }
    if (chamberDrawn) branch.state.tube.resolveChamberDraw(chamberShell, chamberObservers);
    branches.push_back(branch);
  }
  if (branches.empty()) branches.push_back(KnowledgeBranch{1.0, blind});
  return branches;
}

/// Whether two actions differ at most in which copy of an item they spend.
bool sameMoveApartFromCopy(const Action& a, const Action& b) {
  return a.kind == b.kind && a.target == b.target && a.item == b.item && a.stolen == b.stolen &&
         a.stealFrom == b.stealFrom;
}

class Search {
 public:
  Search(const RuleConfig& config, const SolveOptions& options)
      : config_(config), options_(options) {
    // solve() refuses a rule set without a scripted dealer before a search is
    // built, so the default here is never the one that plays.
    if (!dealer::brainFor(config, &brain_)) brain_ = dealer::Brain::Endless;
    // The spread a reload deals the dealer's seat (rules::reloadOutcomes): the
    // pool in order from its seat index.
    const std::vector<Item>& pool = config.itemPool;
    if (options.dealSamples > 0) {
      // A random deal can hand the dealer anything in the pool.
      reloadDealsDealerAdrenaline_ =
          std::find(pool.begin(), pool.end(), Item::Adrenaline) != pool.end();
    }
    for (int d = 0; d < config.itemsDealtPerLoad() && !pool.empty(); ++d) {
      if (pool[static_cast<std::size_t>(d + kDealerSeat) % pool.size()] == Item::Adrenaline) {
        reloadDealsDealerAdrenaline_ = true;
      }
    }
    // The spread passes over a type at its limit and can reach an Adrenaline
    // further on, and a repeated fifth load can deal more than the middle
    // count, so any limit counts as a possible Adrenaline.
    const bool anyLimit = std::any_of(config.itemCaps.begin(), config.itemCaps.end(),
                                      [](std::uint8_t cap) { return cap != 0; });
    if ((anyLimit || config.repeatFifthLoad) &&
        std::find(pool.begin(), pool.end(), Item::Adrenaline) != pool.end()) {
      reloadDealsDealerAdrenaline_ = true;
    }
  }

  /// Put a position into the form the memo stores. Item order and the
  /// dealer's item list are read only by the scripted dealer, so under any
  /// other model every hand is sorted and the list forgotten, which merges
  /// positions that play the same. Under the dealer model the dealer's own
  /// order always matters, and p1's matters only while the dealer can hold
  /// Adrenaline, so p1's hand is sorted when it holds none and no reload the
  /// search still looks through deals it one.
  void canonicalise(GameState* state, int reloadsLeft) const {
    // The load number and the item counts are read only by a reload, so a
    // position the search will not reload from forgets them, as does one
    // whose rules never repeat a load.
    if (reloadsLeft <= 0 || !config_.repeatFifthLoad) {
      state->load = 0;
      state->fifthLive = 0;
      state->fifthBlank = 0;
      state->fifthItems = 0;
    }
    if (reloadsLeft <= 0) state->tallyGap = {};
    if (options_.opponent != OpponentModel::Dealer) {
      for (int i = 0; i < state->playerCount; ++i) state->players[i].hand.sortCanonical();
      state->dealerListCigs = false;
      return;
    }
    if (!options_.mergePlayerHandOrder) return;
    if (state->players[kDealerSeat].hand.holds(Item::Adrenaline)) return;
    if (reloadsLeft > 0 && reloadDealsDealerAdrenaline_) return;
    state->players[options_.seat].hand.sortCanonical();
  }

  double value(const GameState& start, int reloadsLeft) {
    GameState state = start;
    if (state.roundOver()) {
      return state.soleSurvivor() == options_.seat ? 1.0 : 0.0;
    }
    const bool reload = state.needsReload();
    if (reload && reloadsLeft <= 0) {
      budgetReached_ = true;
      return boundaryValue(state, options_.seat);
    }
    if (!reload) {
      // A seat that arrives cuffed is skipped before it can be asked for a move.
      while (rules::applyPendingSkip(&state)) {
        if (state.roundOver()) {
          return state.soleSurvivor() == options_.seat ? 1.0 : 0.0;
        }
      }
    }
    canonicalise(&state, reloadsLeft);

    const MemoKey key{state, reloadsLeft};
    auto found = memo_.find(key);
    if (found != memo_.end()) return found->second;
    // Only a position met for the first time counts, so stopping here never
    // changes the value of one the search has already solved. Past the limit
    // a position is scored by charges in hand and kept, so that meeting it
    // again by another line neither counts it twice nor scores it differently.
    if (++nodes_ > options_.nodeLimit) {
      nodeLimitHit_ = true;
      const double boundary = boundaryValue(state, options_.seat);
      memo_.emplace(key, boundary);
      return boundary;
    }

    double worth = 0.0;
    if (reload) {
      const std::vector<Outcome> branches =
          options_.dealSamples > 0
              ? rules::sampledReloadOutcomes(
                    state, config_, options_.dealSamples,
                    options_.dealSeed ^ (std::uint64_t{0x9e3779b97f4a7c15U} *
                                         static_cast<std::uint64_t>(reloadsLeft)))
              : rules::reloadOutcomes(state, config_, true);
      for (const Outcome& branch : branches) {
        worth += branch.probability * value(branch.state, reloadsLeft - 1);
      }
    } else if (options_.opponent == OpponentModel::Dealer && state.current != options_.seat) {
      // The scripted dealer does not choose between moves. Every turn it
      // starts, including the one after a blank into itself, starts with a
      // fresh memory.
      worth = dealerTurn(state, dealer::Memory{}, reloadsLeft);
    } else {
      worth = choiceValue(state, reloadsLeft);
    }
    memo_.emplace(key, worth);
    return worth;
  }

  /// The value of the seat to move choosing its move.
  double choiceValue(const GameState& state, int reloadsLeft) {
    const bool maximising = state.current == options_.seat;
    std::vector<Action> actions = legalFor(state);
    if (actions.empty()) {
      noMoveBoundary_ = true;
      return boundaryValue(state, options_.seat);
    }
    if (hasHiddenShell(state, state.current)) {
      return blindChoiceValue(state, actions, reloadsLeft, maximising);
    }
    double best = maximising ? -1.0 : 2.0;
    for (const Action& action : actions) {
      const double candidate = actionValue(state, action, reloadsLeft);
      best = maximising ? std::max(best, candidate) : std::min(best, candidate);
    }
    return best;
  }

  /// The value of a position where the seat to move would otherwise be choosing
  /// with sight of a shell it has never seen.
  ///
  /// The seat picks from its own information state, which is the position with
  /// every shell it has not observed returned to the unresolved pool. Its
  /// choice is then played out in the position as it really is. When it cannot
  /// tell two options apart, it is assumed to pick among them evenly, which is
  /// the only assumption available: nothing it knows separates them.
  ///
  /// Moves that differ only in which copy of an item they spend count as one
  /// option, worth the best of its copies, so that holding two copies apart in
  /// the hand does not give a move two shares of the choice. A chosen option is
  /// played with that best copy, the first in move order among equals.
  ///
  /// This runs for whichever seat is to move. The advised seat needs it as much
  /// as an opponent does: once the answer averages over a shell somebody else
  /// looked at, the branches differ in a way the advised seat cannot see, and
  /// a policy that read them would be advice nobody can follow.
  double blindChoiceValue(const GameState& state, const std::vector<Action>& actions,
                          int reloadsLeft, bool maximising) {
    const GameState blind = blindedTo(state, state.current);
    const auto better = [maximising](double candidate, double than) {
      return maximising ? candidate > than + 1e-12 : candidate < than - 1e-12;
    };
    struct Option {
      Action action;
      double seen = 0.0;
    };
    std::vector<Option> options;
    for (const Action& action : actions) {
      const double candidate = actionValue(blind, action, reloadsLeft);
      auto same = std::find_if(options.begin(), options.end(), [&action](const Option& option) {
        return sameMoveApartFromCopy(option.action, action);
      });
      if (same == options.end()) {
        options.push_back(Option{action, candidate});
      } else if (better(candidate, same->seen)) {
        *same = Option{action, candidate};
      }
    }
    std::vector<Action> chosen;
    double bestSeen = maximising ? -1.0 : 2.0;
    for (const Option& option : options) {
      if (better(option.seen, bestSeen)) {
        bestSeen = option.seen;
        chosen.clear();
        chosen.push_back(option.action);
      } else if (std::abs(option.seen - bestSeen) <= 1e-12) {
        chosen.push_back(option.action);
      }
    }
    if (chosen.empty()) {
      noMoveBoundary_ = true;
      return boundaryValue(state, options_.seat);
    }
    double total = 0.0;
    for (const Action& action : chosen) total += actionValue(state, action, reloadsLeft);
    return total / static_cast<double>(chosen.size());
  }

  /// The value of the rest of a dealer turn: one pass, then either the next
  /// pass with the memory it left, or, once a shot has ended the turn, the
  /// position as the ordinary search sees it.
  double dealerTurn(const GameState& start, const dealer::Memory& memory, int reloadsLeft) {
    GameState state = start;
    canonicalise(&state, reloadsLeft);
    const DealerKey key{state, memory, reloadsLeft};
    auto found = dealerMemo_.find(key);
    if (found != dealerMemo_.end()) return found->second;
    if (++nodes_ > options_.nodeLimit) {
      nodeLimitHit_ = true;
      const double boundary = boundaryValue(state, options_.seat);
      dealerMemo_.emplace(key, boundary);
      return boundary;
    }
    const std::vector<dealer::Branch> branches = dealer::step(state, memory, config_, brain_);
    double total = 0.0;
    if (branches.empty()) {
      // Not reachable from a position the search generates; stated rather
      // than hidden if it ever is.
      noMoveBoundary_ = true;
      total = boundaryValue(state, options_.seat);
    }
    for (const dealer::Branch& branch : branches) {
      total += branch.probability * (branch.turnOver
                                         ? value(branch.state, reloadsLeft)
                                         : dealerTurn(branch.state, branch.memory, reloadsLeft));
    }
    dealerMemo_.emplace(key, total);
    return total;
  }

  double actionValue(const GameState& state, const Action& action, int reloadsLeft) {
    double total = 0.0;
    for (const Outcome& branch : rules::apply(state, action, config_)) {
      total += branch.probability * value(branch.state, reloadsLeft);
    }
    return total;
  }

  std::vector<Action> legalFor(const GameState& state) const {
    std::vector<Action> actions = rules::legalActions(state, config_);
    if (state.current == options_.seat || options_.opponentUsesInfoItems) return actions;
    const auto readsShells = [](Item item) {
      return item == Item::MagnifyingGlass || item == Item::BurnerPhone;
    };
    actions.erase(std::remove_if(actions.begin(), actions.end(),
                                 [&readsShells](const Action& action) {
                                   if (action.kind != Action::Kind::UseItem) return false;
                                   // Adrenaline can reach for one of these too.
                                   return readsShells(action.item) ||
                                          (action.isSteal() && readsShells(action.stolen));
                                 }),
                  actions.end());
    if (actions.empty()) actions.push_back(Action::shoot(state.current));
    return actions;
  }

  long long nodes() const { return nodes_; }
  bool budgetReached() const { return budgetReached_; }
  bool nodeLimitHit() const { return nodeLimitHit_; }
  bool truncated() const { return budgetReached_ || nodeLimitHit_ || noMoveBoundary_; }

 private:
  const RuleConfig& config_;
  const SolveOptions& options_;
  dealer::Brain brain_ = dealer::Brain::Endless;
  bool reloadDealsDealerAdrenaline_ = false;
  std::unordered_map<MemoKey, double, MemoHash> memo_;
  std::unordered_map<DealerKey, double, DealerHash> dealerMemo_;
  long long nodes_ = 0;
  bool budgetReached_ = false;
  bool nodeLimitHit_ = false;
  bool noMoveBoundary_ = false;
};

}  // namespace

bool SolveResult::hasTie() const {
  if (ranked.size() < 2) return false;
  if (ranked[1].spendsOnly && !ranked[0].spendsOnly) return false;
  return std::abs(ranked[0].key - ranked[1].key) < 1e-9;
}

std::vector<Action> SolveResult::bestActions(double tolerance) const {
  std::vector<Action> best;
  if (ranked.empty()) return best;
  const ActionValue& front = ranked.front();
  for (const ActionValue& entry : ranked) {
    if (entry.spendsOnly && !front.spendsOnly) continue;
    if (std::abs(front.key - entry.key) <= tolerance) best.push_back(entry.action);
  }
  return best;
}

/// The most items the search deals a seat at the next load: the count of the
/// fifth load once every load repeats it, the highest count among the drawn
/// deals, and otherwise the one count the model holds.
static int mostItemsNextLoad(const GameState& state, const RuleConfig& config, int dealSamples) {
  if (rules::repeatsFifth(state, config)) return state.fifthItems;
  if (dealSamples <= 0) return config.itemsDealtPerLoad();
  return std::min<int>(config.itemsPerLoad + dealSamples - 1,
                       std::max(config.itemsPerLoad, config.itemsPerLoadMax));
}

SpendReason spendReason(const GameState& state, int mover, const Action& action,
                        const RuleConfig& config, int reloadBudget, int dealSamples) {
  // Adrenaline cannot take an Adrenaline (PermissionManager.gd 65-80).
  if (action.item != Item::Adrenaline) {
    for (int other = 0; other < state.playerCount; ++other) {
      if (other == mover || !state.players[other].alive()) continue;
      if (state.players[other].hand.holds(Item::Adrenaline)) return SpendReason::Adrenaline;
    }
  }
  // A deal stops at the table limit (ItemManager.gd 258, 279, 346-347).
  const int held = state.players[mover].itemCount();
  if (reloadBudget > 0 && held + mostItemsNextLoad(state, config, dealSamples) > config.itemLimit) {
    return SpendReason::Room;
  }
  return SpendReason::None;
}

bool dealerSupported(const GameState& state, const RuleConfig& config, const SolveOptions& options,
                     std::string* reason) {
  dealer::Brain brain = dealer::Brain::Endless;
  if (state.playerCount != 2) {
    *reason = "the scripted dealer plays a table of two seats, and this position has " +
              std::to_string(static_cast<int>(state.playerCount));
    return false;
  }
  if (!dealer::brainFor(config, &brain)) {
    *reason = "the scripted dealer plays story mode and double or nothing, not multiplayer";
    return false;
  }
  if (options.seat != 0) {
    *reason = "the scripted dealer is p2, so the advised seat must be p1";
    return false;
  }
  return true;
}

std::string describeAssumptions(const RuleConfig& config, const SolveOptions& options,
                                const GameState* state) {
  std::ostringstream out;
  RuleConfig used = config;
  if (state != nullptr && rules::repeatsFifth(*state, config)) {
    used.itemsPerLoad = state->fifthItems;
    used.itemsPerLoadMax = state->fifthItems;
  }
  std::string model = used.describe();
  if (options.dealSamples > 0) {
    // The count is drawn, not held at one value, when the deals are drawn.
    const std::string held = ", modelled at ";
    const std::size_t at = model.find(held);
    if (at != std::string::npos) {
      const std::size_t end = model.find(',', at + held.size());
      model.replace(at, (end == std::string::npos ? model.size() : end) - at, ", drawn at random");
    }
  }
  out << "Model: " << model << ". ";
  const bool scripted = options.opponent == OpponentModel::Dealer;
  if (scripted) {
    dealer::Brain brain = dealer::Brain::Endless;
    dealer::brainFor(config, &brain);
    out << "The other seat is the dealer, and it plays the game's own dealer script with its "
        << dealer::brainName(brain)
        << " rules: it uses items, aims and flips coins as the decompiled script does, rather "
           "than playing to minimise your chance of surviving the round. ";
  } else {
    out << (options.opponent == OpponentModel::Paranoid ? "Every other seat" : "The other seat")
        << " plays to minimise your chance of surviving the round";
    if (!options.opponentUsesInfoItems) {
      out << ", spending no magnifying glasses or burner phones, so it is modelled "
             "slightly weaker than a player who tracks shells";
    }
    out << ". ";
  }
  out << "The answer is given from what the advised seat has seen: a shell only somebody else "
         "has looked at is unknown to you and known to them, and the value averages over how it "
         "could have fallen. Approximations: the search looks through "
      << options.reloadBudget << " reload" << (options.reloadBudget == 1 ? "" : "s")
      << " and scores a round still going past that by each seat's share of the charges left; ";
  if (options.dealSamples > 0) {
    out << "a reload deals items at random as the game does"
        << (used.itemsPerLoadMax > used.itemsPerLoad
                ? ", with the count spread evenly over its range"
                : "")
        << ", and the answer averages over " << options.dealSamples << " such deal"
        << (options.dealSamples == 1 ? "" : "s")
        << " for each load, so it carries sampling error; ";
  } else {
    const bool capped = std::any_of(config.itemCaps.begin(), config.itemCaps.end(),
                                    [](std::uint8_t cap) { return cap != 0; });
    out << "a reload deals each seat one fixed set of items, taken from the pool in order"
        << (capped ? " and passing over any type the seat is at its cap for" : "")
        << ", rather than a random draw; every reload deals the same number of items, the one "
           "named above; ";
  }
  out << "a choice does not infer a shell's type from what another seat chose to do; ";
  // The dealer acts on every shell it has seen, so its memory has no limit.
  if (!scripted) {
    out << "at most " << options.opponentKnowledgeLimit
        << " shells that only another seat has looked at are averaged over, and past that they "
           "are treated as seen by nobody; ";
  }
  out << "and a seat that has not seen a shell picks evenly between moves it cannot tell apart, "
         "ranking them as though no other seat had seen that shell either. ";
  // The script's own guard keeps the dealer off medicine at one charge, so a
  // failed dose can only cross the heal floor when the floor is above two.
  if (scripted && config.healFloor > 2) {
    out << "For the dealer, a failed Expired Medicine always costs it a charge, even below the "
           "heal floor, where the script leaves its charges as they were. ";
  }
  out << "Where these rules differ from the game's, such as the loads of a story stage, "
         "docs/RULES.md lists the difference. Values are the probability of being the last "
         "player standing in this round.";
  return out.str();
}

namespace {

/// Said with every answer the search could not finish within the node limit.
constexpr const char* kStoppedEarly = " The search stopped early; these chances may be off.";

/// Said when the scripted dealer is to move at the root and the position gives
/// it no memory.
constexpr const char* kStartOfTurn =
    " A position with the dealer to move and no dealer= memory is taken as the start of its "
    "turn, so anything it decided earlier in that turn (the target a coin chose before it "
    "sawed the barrel, medicine already taken, what it worked out about the chamber) is not "
    "carried over.";

/// Values closer than this are a tie, as in `SolveResult::bestActions`.
constexpr double kTie = 1e-9;

/// The position with every shell a seat can work out from the counts marked as
/// seen by that seat: once the shells it has seen account for every live one,
/// or every blank, the rest are the other type. A Magnifying Glass on a tube
/// of live shells pins the chamber down without telling anybody anything, and
/// this is what makes that position compare equal to the one before it. A seat
/// works from the counts it holds, so a chamber flipped out of its sight, or
/// before anybody saw it, fires as the opposite of what those counts say it
/// was loaded as.
GameState settled(const GameState& state) {
  GameState out = state;
  Tube& tube = out.tube;
  const int shells = std::min<int>(tube.size(), kMaxShells);
  for (int seat = 0; seat < out.playerCount; ++seat) {
    Tube held = state.tube;
    held.unflipFor(seat);
    int live = held.live;
    int blank = held.blank;
    for (int i = 0; i < shells; ++i) {
      if (!held.knows(seat, i)) continue;
      if (held.truth[i] == Shell::Live) --live;
      if (held.truth[i] == Shell::Blank) --blank;
    }
    if (live > 0 && blank > 0) continue;
    const Shell rest = live > 0 ? Shell::Live : Shell::Blank;
    for (int i = 0; i < shells; ++i) {
      if (held.knows(seat, i)) continue;
      const std::uint8_t observer = static_cast<std::uint8_t>(1u << seat);
      if (tube.truth[i] != Shell::Unknown) {
        // Another seat has seen it or worked it out, and it is the same shell.
        tube.knownBy[i] = static_cast<std::uint8_t>(tube.knownBy[i] | observer);
      } else if (i == 0) {
        tube.resolveChamberDraw(rest, observer);
      } else {
        tube.resolve(i, rest, observer);
      }
    }
  }
  return out;
}

/// Whether `action` spends an item and changes nothing else: every way it can
/// fall leaves the position as it was, less the copy it spends, with nothing
/// learned that the counts did not already say.
bool spendsOnly(const GameState& state, const Action& action, const RuleConfig& config) {
  if (action.kind != Action::Kind::UseItem || action.isSteal()) return false;
  GameState paid = state;
  paid.players[state.current].hand.removeCopy(action.item,
                                              action.isAdrenalineAlone() ? 0 : action.copy);
  const GameState before = settled(paid);
  const std::vector<Outcome> outcomes = rules::apply(state, action, config);
  return !outcomes.empty() &&
         std::all_of(outcomes.begin(), outcomes.end(),
                     [&before](const Outcome& out) { return settled(out.state) == before; });
}

/// Why a position cannot be answered under this model, or empty when it can.
std::string refusalFor(const Position& position, const RuleConfig& config,
                       const SolveOptions& options) {
  if (!(position.dealerMemory == dealer::Memory{}) && options.opponent != OpponentModel::Dealer) {
    return "dealer describes the scripted dealer; use --opponent dealer";
  }
  if (options.opponent == OpponentModel::Dealer) {
    dealer::Brain brain = dealer::Brain::Endless;
    dealer::brainFor(config, &brain);
    std::string error;
    if (!dealer::validateMemory(position, brain, &error)) return error;
    // The dealer's script uses a phone, its own or a stolen one, only with
    // more than two shells in the tube (DealerIntelligence.gd 187).
    for (const UnseenRead& read : position.unseenReads) {
      if (read.seat != kDealerSeat || read.sizeAtUse > 2) continue;
      return "phoned=p2@" + std::to_string(read.sizeAtUse) +
             " cannot happen: the dealer uses a burner phone only with more than two shells in "
             "the tube";
    }
  }
  for (const UnseenRead& read : position.unseenReads) {
    if (read.seat != options.seat) continue;
    const std::string seat = "p" + std::to_string(options.seat + 1);
    std::string message = "phoned names ";
    message += seat;
    message += ", the seat being advised, which saw where its own phone looked; give known=";
    message += seat;
    message += " instead";
    return message;
  }
  return "";
}

/// Whether the dealer's memory says it has seen the chamber. The memory then
/// follows the chamber into every way it could have fallen. A belief left from
/// the shell before it stays what it is however the chamber fell.
bool dealerSawChamber(const Position& position) {
  return position.dealerMemory.knows && !position.dealerMemory.believed &&
         position.state.tube.knows(kDealerSeat, 0);
}

/// The memory the dealer's turn goes on with in one root start.
dealer::Memory memoryFor(const Position& position, const GameState& start) {
  dealer::Memory memory = position.dealerMemory;
  if (dealerSawChamber(position)) {
    memory.known = start.tube.truth[0];
    memory.target = memory.known == Shell::Live ? dealer::Target::Player : dealer::Target::Self;
  }
  return memory;
}

/// Sort every hand and forget the dealer's item list, under the models that
/// read neither.
void canonicalRoot(GameState* state, const SolveOptions& options) {
  if (options.opponent == OpponentModel::Dealer) return;
  for (int i = 0; i < state->playerCount; ++i) state->players[i].hand.sortCanonical();
  state->dealerListCigs = false;
}

/// What the answer did with shells another seat has looked at, appended to the
/// assumptions whenever there were any.
/// `position` is the one asked about, whose memory says whether the dealer is
/// acting on a chamber it has seen.
std::string knowledgeNote(const SolveResult& result, const Position& position,
                          const RuleConfig& config, const SolveOptions& options) {
  if (result.opponentKnownShells <= 0) return "";
  const bool scripted = options.opponent == OpponentModel::Dealer;
  dealer::Brain brain = dealer::Brain::Endless;
  dealer::brainFor(config, &brain);
  std::ostringstream extra;
  extra << (scripted ? " The dealer has looked at " : " Another seat has looked at ")
        << result.opponentKnownShells << " shell" << (result.opponentKnownShells == 1 ? "" : "s")
        << " that you have not";
  if (result.opponentKnowledgeDropped) {
    extra << ", which is more than this answer averages over, so they are treated as seen "
             "by nobody and the opponent is modelled weaker than it is";
  } else if (scripted && brain == dealer::Brain::Story && dealerSawChamber(position) &&
             !position.state.tube.sawed && !position.state.tube.knows(options.seat, 0)) {
    // A sawed barrel would have shown every seat the chamber the dealer saw.
    extra << ", and the answer is the average over how those could have fallen, against a "
             "dealer that acts on the chamber it has seen this turn";
  } else if (scripted && brain == dealer::Brain::Story) {
    // Only the endless rules deduce the chamber from shells seen before the
    // turn, so the story dealer plays the same whichever way they fell.
    extra << ", but the story rules do not use what it has seen, so this does not change the "
             "answer";
  } else if (scripted) {
    extra << ", and the answer is the average over how those could have fallen, against a "
             "dealer that remembers which";
  } else {
    extra << ", and the answer is the average over how those could have fallen, against a "
             "seat that knows which. Only the move being asked about gets that treatment: "
             "deeper in the search this seat picks as though nobody had looked, which "
             "understates the other seat in those lines";
  }
  extra << ".";
  return extra.str();
}

}  // namespace

static SolveResult solveAt(const Position& position, const RuleConfig& config,
                           const SolveOptions& options) {
  const GameState& state = position.state;
  SolveResult result;
  result.assumptions = describeAssumptions(config, options, &state);
  if (options.seat < 0 || options.seat >= state.playerCount) {
    // Nothing sensible can be said about a seat that is not at the table, and
    // the value would otherwise be read from past the end of the seats.
    result.assumptions = "No such seat in this position.";
    return result;
  }
  // A refusal names the seat to move too, and as in an answer that is the seat
  // after one that loses its turn.
  GameState toMove = state;
  while (!toMove.needsReload() && rules::applyPendingSkip(&toMove)) {
    if (toMove.roundOver()) break;
  }
  result.mover = toMove.current;
  if (options.opponent == OpponentModel::Dealer) {
    std::string reason;
    if (!dealerSupported(state, config, options, &reason)) {
      result.refused = true;
      result.assumptions = "Not solved: " + reason + ".";
      return result;
    }
  }
  const std::string refusal = refusalFor(position, config, options);
  if (!refusal.empty()) {
    result.refused = true;
    result.assumptions = "Not solved: " + refusal;
    return result;
  }

  // Answer from the information state of the seat being advised. A shell it has
  // not seen goes back into the unresolved pool, so the search cannot tell it
  // what is in the chamber on the strength of somebody else having looked. What
  // it does keep is that somebody looked: each such shell splits the position
  // into the ways it could have fallen, and every branch is solved against an
  // opponent that knows which one it is in. Phone reads it never saw the result
  // of split it first, into the shells each read could have named.
  //
  // The dealer works out the chamber from every shell it has seen
  // (DealerIntelligence.gd 96-104 and 282-303), so against the dealer every
  // one of them is drawn, however many there are. The limit is for the
  // minimising opponent.
  const int limit =
      options.opponent == OpponentModel::Dealer ? kMaxShells : options.opponentKnowledgeLimit;
  // A dealer that has seen the chamber saws the barrel only when it is live
  // (DealerIntelligence.gd 181 and 203-215), so a sawed barrel in front of it
  // tells every seat what the chamber holds.
  GameState rooted = state;
  if (dealerSawChamber(position) && rooted.tube.sawed) {
    rooted.tube.knownBy[0] = static_cast<std::uint8_t>((1u << rooted.playerCount) - 1u);
  }
  std::vector<GameState> starts;
  std::vector<double> weights;
  std::vector<dealer::Memory> memories;
  for (const ReadExpansion& reads : expandReads(position, options.seat, config.mode)) {
    int counted = 0;
    bool dropped = false;
    const std::vector<KnowledgeBranch> branches =
        knowledgeBranches(rooted, options.seat, limit, reads, &counted, &dropped);
    if (reads.weight > 0.0) {
      result.opponentKnownShells = std::max(result.opponentKnownShells, counted);
      if (dropped) result.opponentKnowledgeDropped = true;
    }
    for (const KnowledgeBranch& branch : branches) {
      GameState start = branch.state;
      const dealer::Memory memory = memoryFor(position, start);
      // A load comes before any turn and settles by its own rules whether a
      // restrained seat is freed, so nobody is skipped on an empty tube.
      while (!start.needsReload() && rules::applyPendingSkip(&start)) {
        if (start.roundOver()) break;
      }
      canonicalRoot(&start, options);
      starts.push_back(start);
      weights.push_back(reads.weight * branch.probability);
      memories.push_back(memory);
    }
  }
  // Whether a seat is skipped, whether the round is over and whether the tube
  // needs filling are all settled by charges and counts, which every branch
  // shares, so the first branch answers them for all of them.
  const GameState& first = starts.front();

  result.mover = first.current;
  Search search(config, options);
  const auto finish = [&]() {
    result.nodes = search.nodes();
    result.budgetReached = search.budgetReached();
    result.nodeLimitHit = search.nodeLimitHit();
    result.truncated = search.truncated();
    result.assumptions += knowledgeNote(result, position, config, options);
    if (result.nodeLimitHit) result.assumptions += kStoppedEarly;
  };
  if (first.roundOver()) {
    result.value = first.soleSurvivor() == options.seat ? 1.0 : 0.0;
    return result;
  }
  const auto average = [&](const std::vector<double>& values) {
    double total = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) total += weights[i] * values[i];
    return total;
  };
  const auto averageOver = [&](const std::vector<GameState>& over, const Action* action) {
    std::vector<double> values;
    values.reserve(over.size());
    for (const GameState& start : over) {
      values.push_back(action == nullptr
                           ? search.value(start, options.reloadBudget)
                           : search.actionValue(start, *action, options.reloadBudget));
    }
    return average(values);
  };

  if (first.needsReload()) {
    result.value = averageOver(starts, nullptr);
    finish();
    return result;
  }

  // The scripted dealer to move has no moves to rank. Its turn goes on from
  // the memory the position gives, which is a fresh one unless it says
  // otherwise, and what it has already seen is in each branch.
  if (options.opponent == OpponentModel::Dealer &&
      static_cast<int>(first.current) != options.seat) {
    std::vector<double> values;
    values.reserve(starts.size());
    for (std::size_t i = 0; i < starts.size(); ++i) {
      values.push_back(search.dealerTurn(starts[i], memories[i], options.reloadBudget));
    }
    result.value = average(values);
    if (position.dealerMemory == dealer::Memory{}) result.assumptions += kStartOfTurn;
    finish();
    return result;
  }

  // Values are always the solved seat's chance of surviving. The ordering
  // belongs to whoever is holding the gun, and when that is an opponent it has
  // to rank its moves by what it can see rather than by what we have seen.
  const bool mine = static_cast<int>(first.current) == options.seat;
  // What a mover has not seen differs from start to start: an unheard phone may
  // have named the very shell we know, or another one.
  const bool hidden =
      !mine && std::any_of(starts.begin(), starts.end(), [](const GameState& start) {
        return hasHiddenShell(start, start.current);
      });
  std::vector<GameState> seen;
  if (hidden) {
    for (const GameState& start : starts) seen.push_back(blindedTo(start, start.current));
  }

  struct Ranked {
    Action action;
    double value = 0.0;  ///< the solved seat's chance, in the position as it is
    double key = 0.0;    ///< what the seat holding the gun is choosing on
    bool spendsOnly = false;
  };
  std::vector<Ranked> rows;
  for (const Action& action : search.legalFor(first)) {
    Ranked row;
    row.action = action;
    row.value = averageOver(starts, &action);
    row.key = hidden ? averageOver(seen, &action) : row.value;
    row.spendsOnly = std::all_of(starts.begin(), starts.end(), [&](const GameState& start) {
      return spendsOnly(start, action, config);
    });
    rows.push_back(row);
  }
  std::stable_sort(rows.begin(), rows.end(), [mine](const Ranked& a, const Ranked& b) {
    return mine ? a.key > b.key : a.key < b.key;
  });
  // Past the last reload the search looks through, every item in hand is worth
  // nothing, so spending one for nothing ties with keeping it whenever nothing
  // before then needs it. Within each run of tied rows such a move goes last,
  // where rounding in the sums would otherwise put it anywhere.
  for (auto run = rows.begin(); run != rows.end();) {
    const double key = run->key;
    const auto end = std::find_if(
        run, rows.end(), [key](const Ranked& row) { return std::abs(row.key - key) > kTie; });
    std::stable_partition(run, end, [](const Ranked& row) { return !row.spendsOnly; });
    run = end;
  }
  for (const Ranked& row : rows) {
    ActionValue entry;
    entry.action = row.action;
    entry.value = row.value;
    entry.key = row.key;
    entry.spendsOnly = row.spendsOnly;
    result.ranked.push_back(entry);
  }
  // Read the position's worth from the search rather than from the front of the
  // list: an opponent that cannot tell its options apart makes the position
  // worth the average over them, not the worst of them. The advised seat is the
  // exception. Its own move is chosen on the averaged rows, which already
  // account for an opponent that has looked, while the search picks each
  // branch's move without sight of the other branches. Taking the front row
  // keeps the value and the recommendation the same answer.
  if (rows.empty()) {
    result.value = boundaryValue(first, options.seat);
  } else if (mine) {
    result.value = rows.front().value;
  } else {
    result.value = averageOver(starts, nullptr);
  }
  finish();
  return result;
}

namespace {

/// Whether two answers recommend the same move. With nothing to rank, the
/// scripted dealer to move, there is no move to disagree on.
bool sameRecommendation(const SolveResult& a, const SolveResult& b) {
  if (a.ranked.empty() || b.ranked.empty()) return a.ranked.empty() && b.ranked.empty();
  return a.ranked.front().action == b.ranked.front().action;
}

}  // namespace

SolveResult solve(const Position& position, const RuleConfig& config, const SolveOptions& options) {
  if (!options.deepen) {
    SolveResult result = solveAt(position, config, options);
    result.reloadsSearched = options.reloadBudget;
    return result;
  }
  SolveResult answer;
  bool have = false;
  long long nodes = 0;
  std::string why;
  for (int depth = 0; depth <= options.reloadBudget; ++depth) {
    SolveOptions at = options;
    at.deepen = false;
    at.reloadBudget = depth;
    SolveResult result = solveAt(position, config, at);
    nodes += result.nodes;
    if (result.refused) return result;
    if (result.nodeLimitHit && have) {
      why = " The search through " + std::to_string(depth) + " reload" + (depth == 1 ? "" : "s") +
            " did not finish within the node limit, so this is the answer through " +
            std::to_string(depth - 1) + ".";
      break;
    }
    const bool agrees = have && sameRecommendation(answer, result);
    answer = result;
    answer.reloadsSearched = depth;
    have = true;
    if (result.nodeLimitHit) break;
    if (!result.budgetReached) {
      answer.settled = true;
      why = " Every line ends within " + std::to_string(depth) + " reload" +
            (depth == 1 ? "" : "s") + ", so the search went no deeper.";
      break;
    }
    if (agrees) {
      answer.settled = true;
      why = " The best move through " + std::to_string(depth) + " reload" +
            (depth == 1 ? "" : "s") + " is the one through " + std::to_string(depth - 1) +
            ", so the search went no deeper.";
      break;
    }
    if (depth == options.reloadBudget) {
      why = " The search stopped at its most of " + std::to_string(depth) + " reload" +
            (depth == 1 ? "" : "s") + " with the best move still changing.";
    }
  }
  answer.nodes = nodes;
  answer.assumptions += why;
  return answer;
}

SolveResult solve(const GameState& state, const RuleConfig& config, const SolveOptions& options) {
  Position position;
  position.state = state;
  return solve(position, config, options);
}

double solveValue(const GameState& state, const RuleConfig& config, const SolveOptions& options) {
  return solve(state, config, options).value;
}

}  // namespace bsr
