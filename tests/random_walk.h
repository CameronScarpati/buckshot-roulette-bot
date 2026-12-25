#pragma once

/// Positions reached by legal play, for the tests that sweep over many of them.
///
/// A walk starts a round, then repeats: draw one legal move, draw one branch of
/// it, and reload when the tube runs dry. With `scriptedDealer` set, p2 plays the
/// dealer's script one pass at a time instead of drawing moves. Every draw comes from a standard
/// Mersenne Twister and the reductions written here, so a seed gives the same
/// positions with every compiler and library.

#include <cstdint>
#include <random>
#include <vector>

#include "engine/Dealer.h"
#include "engine/Rules.h"

namespace bsr {

class RandomWalk {
 public:
  RandomWalk(const RuleConfig& config, int players, int charges, std::uint32_t seed,
             bool scriptedDealer = false)
      : config_(config), rng_(seed), scripted_(scriptedDealer) {
    state_.playerCount = static_cast<std::uint8_t>(players);
    for (int seat = 0; seat < players; ++seat) {
      state_.players[seat].hp = static_cast<std::uint8_t>(charges);
      state_.players[seat].maxHp = static_cast<std::uint8_t>(charges);
    }
    // Counting from a stated load keeps the round's load number in every
    // position the walk meets.
    state_.load = 1;
    reload();
  }

  const GameState& state() const { return state_; }
  /// What the scripted dealer carries into its next pass.
  const dealer::Memory& memory() const { return memory_; }

  /// An integer from 0 to `count` - 1. The bias of a plain remainder is far
  /// below anything these tests measure.
  int below(int count) { return static_cast<int>(rng_() % static_cast<std::uint32_t>(count)); }

  /// Play one move, and the reload it leads to. Returns false once the round is
  /// over.
  bool step() {
    if (state_.roundOver()) return false;
    if (scripted_ && state_.current == 1) {
      dealerPass();
    } else {
      move();
    }
    if (state_.roundOver()) return true;
    if (state_.needsReload()) {
      reload();
    } else {
      while (rules::applyPendingSkip(&state_)) {
      }
    }
    return true;
  }

 private:
  void move() {
    const std::vector<Action> actions = rules::legalActions(state_, config_);
    // Shots are drawn for one move in four, so that items get used before a
    // round ends.
    std::vector<Action> shots;
    std::vector<Action> uses;
    for (const Action& action : actions) {
      (action.kind == Action::Kind::Shoot ? shots : uses).push_back(action);
    }
    const std::vector<Action>& from = uses.empty() || below(4) == 0 ? shots : uses;
    const Action action = from[static_cast<std::size_t>(below(static_cast<int>(from.size())))];
    state_ = draw(rules::apply(state_, action, config_)).state;
  }

  void dealerPass() {
    dealer::Brain brain = dealer::Brain::Endless;
    dealer::brainFor(config_, &brain);
    const dealer::Branch branch = draw(dealer::step(state_, memory_, config_, brain));
    state_ = branch.state;
    memory_ = branch.memory;
  }

  /// One of `branches`, each as likely as its probability says.
  template <typename Branch>
  Branch draw(const std::vector<Branch>& branches) {
    double left = static_cast<double>(rng_()) / 4294967296.0;
    for (const Branch& branch : branches) {
      left -= branch.probability;
      if (left < 0.0) return branch;
    }
    return branches.back();
  }

  void reload() {
    const std::uint64_t dealSeed = rng_();
    state_ = draw(rules::sampledReloadOutcomes(state_, config_, 4, dealSeed)).state;
    // A Beer on the last shell ends the pass, and a load starts a new turn.
    memory_ = dealer::Memory{};
  }

  RuleConfig config_;
  std::mt19937 rng_;
  bool scripted_ = false;
  dealer::Memory memory_;
  GameState state_;
};

}  // namespace bsr
