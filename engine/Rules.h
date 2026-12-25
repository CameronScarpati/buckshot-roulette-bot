#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "engine/Config.h"
#include "engine/State.h"

namespace bsr {

/// The rules, as pure functions over a state. Nothing here reads input, writes
/// output, holds a random number generator or owns memory beyond its return
/// value, which is what lets the same code run the game, the solver and the
/// tests.
namespace rules {

/// Every action the seat to move may take, which is every item use and steal
/// the game allows, including ones that change nothing but the hand: the game
/// refuses only a saw on a sawed barrel, a restraint on a seat that is already
/// restrained or owed a turn, a second restraint in one turn, and stealing an
/// Adrenaline (PermissionManager.gd 65-80, ItemInteraction.gd 117-182,
/// DealerIntelligence.gd 177-180).
///
/// One action is listed per run of adjacent copies of a type, because using
/// any copy in a run leaves the same hand; a type held in more than one run
/// gets one action per run, marked `named`. The order is fixed: shoot self,
/// shoot the other seats in seat order, own uses by type then copy then
/// restraint victim, Adrenaline on its own, then steals by victim seat, type,
/// copy and restraint victim.
std::vector<Action> legalActions(const GameState& state, const RuleConfig& config);

/// Apply `action`, returning every branch with its probability. Deterministic
/// actions return one branch. Chance enters in three places: resolving a shell
/// the model has not pinned down, the position a Burner Phone points at, and
/// Expired Medicine.
///
/// The returned states may have an empty tube, in which case the caller decides
/// how the reload happens: `reloadOutcomes` for a solver, `Table::load` for a
/// live game. Probabilities in the result sum to one.
std::vector<Outcome> apply(const GameState& state, const Action& action, const RuleConfig& config);

/// Every load a reload can produce, with probabilities, for a solver. When
/// `dealItems` is set, each seat is dealt one deterministic spread of items
/// from the pool rather than a distribution over deals, because enumerating
/// item multisets would multiply the state space by thousands per reload. The
/// game draws every item at random; docs/RULES.md lists this spread, and the
/// one count it deals, among the approximations.
std::vector<Outcome> reloadOutcomes(const GameState& state, const RuleConfig& config,
                                    bool dealItems);

/// Every load a reload can produce, each paired with `samples` deals drawn at
/// random the way the game draws them: every living seat takes the load's
/// count of items, one at a time, each type in the pool equally likely, and
/// stops at the table limit (ItemManager.gd 229-236, 346-347). The count is
/// spread evenly over its range (RoundManager.gd 154): sample k deals the k-th
/// count of the range, wrapping round, so a multiple of the range's length
/// gives every count the same weight. Each branch carries the load's
/// probability divided by `samples`.
///
/// The deals are drawn from `seed` and the sample index alone, so every
/// position handed the same seed meets the same deals, as far as the types each
/// hand may still be dealt allow. Two moves compared at one reload are then
/// compared over the same futures, which keeps the sampling noise out of the
/// difference between them.
std::vector<Outcome> sampledReloadOutcomes(const GameState& state, const RuleConfig& config,
                                           int samples, std::uint64_t seed);

/// The shell compositions a reload may draw, as (live, blank, probability).
std::vector<std::tuple<std::uint8_t, std::uint8_t, double>> loadDistribution(
    const RuleConfig& config);

/// The shell compositions the next load of `state` may draw. Once the tube
/// holds a round's fifth load or a later one and the rule set repeats the
/// fifth, the next load is the fifth again, with probability one.
std::vector<std::tuple<std::uint8_t, std::uint8_t, double>> nextLoads(const GameState& state,
                                                                      const RuleConfig& config);

/// Whether the next load of `state` repeats the round's fifth.
bool repeatsFifth(const GameState& state, const RuleConfig& config);

/// Count a load just dealt into `state->load`, keeping the fifth's shells and
/// item count, when the load is known. A table counts from its first load; a
/// position that does not state its load stays unknown.
void countLoad(GameState* state, std::uint8_t live, std::uint8_t blank, std::uint8_t items);

/// Whether the rule set's limits let `seat` be dealt one more `item`.
bool mayBeDealt(const GameState& state, int seat, Item item, const RuleConfig& config);

/// The items `seat` draws its next item from: the rule set's pool in order,
/// less every type at its limit, and less the Hand Saw when `noSaw` is set.
std::vector<Item> dealPool(const GameState& state, int seat, const RuleConfig& config, bool noSaw);

/// Move the game's item counts as a steal of `stolen` by `thief` does. Only a
/// two-seat table in story mode or Double or Nothing keeps counts.
void noteSteal(GameState* state, int thief, Item stolen, const RuleConfig& config);

/// Load `live` and `blank` shells into an empty tube and apply what a load does
/// to the table: a sawed barrel stays sawed where the rules say so, handcuffs
/// come off where the rules say so, the turn goes to the seat the rules name
/// (or the next living seat after it), and no restraint has been spent this
/// turn. Items are dealt separately, and the dealer's list is left alone.
void reloadInto(GameState* state, std::uint8_t live, std::uint8_t blank, const RuleConfig& config);

/// Charges a shot that hits `player` for `hit` takes away. With a heal floor
/// above one, the third story stage, a hit on a seat at or above the floor
/// leaves it on at least one charge: the game cuts the seat's life support
/// instead of killing it (DeathManager.gd 51-53, 94-100; HealthCounter.gd 91,
/// 96-105). Below the floor any hit is plain subtraction.
void shotDamage(PlayerState* player, int hit, const RuleConfig& config);

/// The chance that a Burner Phone used by `seat` at a table of `playerCount`
/// seats, playing `mode`, names each offset of a tube of `size` shells, indexed by offset. The
/// player's phone picks 1 to size - 1 and moves a pick of 7 to 6
/// (BurnerPhone.gd 13-15); the dealer's, seat 2 of a single-player table, picks 1 to
/// size - 1 evenly (DealerIntelligence.gd 187-194). Multiplayer has no dealer,
/// so every seat there has the player's phone. A tube of one shell gives
/// nothing.
std::array<double, kMaxShells> phoneOffsetWeights(int seat, int playerCount, int size, Mode mode);

/// Whether the seat to move is about to be skipped by handcuffs, and the state
/// that results from consuming the skip. Callers apply this before asking for
/// legal actions.
bool applyPendingSkip(GameState* state);

}  // namespace rules
}  // namespace bsr
