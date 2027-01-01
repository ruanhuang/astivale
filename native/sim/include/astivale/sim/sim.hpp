#pragma once
#include <cstdint>
#include <vector>
#include "astivale/core/fixed.hpp"

namespace astivale::sim {

enum class CommandType : uint32_t { kAddResidents = 1, kBuildHomes = 2 };

struct Command {
  uint64_t tick = 0;
  CommandType type = CommandType::kAddResidents;
  int64_t amount = 0;
};

// Minimal deterministic aggregate sim (Phase 0 P5 harness):
// authoritative state is cohort counts, never per-resident objects.
class Sim {
 public:
  explicit Sim(uint64_t seed) : seed_(seed) {}
  // Restore from a verified snapshot (save load). Pending commands are
  // not part of a snapshot; the caller re-enqueues future commands
  // from the command log.
  static Sim restore(uint64_t seed, uint64_t tick, int64_t population,
                     int64_t homes) {
    Sim sim(seed);
    sim.tick_ = tick;
    sim.population_ = population;
    sim.homes_ = homes;
    return sim;
  }
  uint64_t seed() const { return seed_; }
  void enqueue(Command c) { pending_.push_back(c); }
  void tick();
  uint64_t tick_count() const { return tick_; }
  int64_t population() const { return population_; }
  int64_t homes() const { return homes_; }
  uint64_t state_hash() const;

 private:
  uint64_t seed_;
  uint64_t tick_ = 0;
  int64_t population_ = 0;
  int64_t homes_ = 0;
  std::vector<Command> pending_;
};

}  // namespace astivale::sim
