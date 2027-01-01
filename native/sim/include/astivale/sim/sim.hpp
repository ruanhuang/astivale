#pragma once
#include <cstdint>
#include <utility>
#include <vector>
#include "astivale/core/fixed.hpp"
#include "astivale/sim/cohorts.hpp"

namespace astivale::sim {

enum class CommandType : uint32_t { kAddResidents = 1, kBuildHomes = 2 };

struct Command {
  uint64_t tick = 0;
  CommandType type = CommandType::kAddResidents;
  int64_t amount = 0;
};

// Deterministic aggregate sim: authoritative population state is the
// cohort table (snapshot v2, docs/SNAPSHOT_V2.md); population() is
// derived, never stored. Pending commands are not part of a
// snapshot; the caller re-enqueues future commands from the log.
class Sim {
 public:
  explicit Sim(uint64_t seed) : seed_(seed) {}
  // Restore from a verified snapshot (save load).
  static Sim restore(uint64_t seed, uint64_t tick, CohortTable cohorts,
                     int64_t homes) {
    Sim sim(seed);
    sim.tick_ = tick;
    sim.cohorts_ = std::move(cohorts);
    sim.homes_ = homes;
    return sim;
  }
  // Scalar restore: v1 snapshot migration path only (synthesises the
  // founding cohort; see snapshot.hpp decode).
  static Sim restore(uint64_t seed, uint64_t tick, int64_t population,
                     int64_t homes) {
    CohortTable cohorts;
    cohorts.resize(1);
    cohorts.residents[0] = population > 0 ? population : 0;
    cohorts.employed[0] = cohorts.residents[0] * 3 / 5;
    return restore(seed, tick, std::move(cohorts), homes);
  }
  uint64_t seed() const { return seed_; }
  void enqueue(Command c) { pending_.push_back(c); }
  void tick();
  uint64_t tick_count() const { return tick_; }
  int64_t population() const { return cohorts_.total_residents(); }
  int64_t homes() const { return homes_; }
  const CohortTable& cohorts() const { return cohorts_; }
  uint64_t state_hash() const;

 private:
  uint64_t seed_;
  uint64_t tick_ = 0;
  CohortTable cohorts_;
  int64_t homes_ = 0;
  std::vector<Command> pending_;
};

}  // namespace astivale::sim
