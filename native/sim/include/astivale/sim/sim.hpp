#pragma once
#include <cstdint>
#include <utility>
#include <vector>
#include "astivale/core/fixed.hpp"
#include "astivale/sim/cohorts.hpp"

namespace astivale::sim {

enum class CommandType : uint32_t {
  kAddResidents = 1,
  kBuildHomes = 2,
  kAddJobs = 3,  // workplaces built/closed (amount may be negative)
  // Service capacity built/closed, residents served at full
  // coverage (plan 11.3 needs); amount may be negative.
  kAddFoodCapacity = 4,
  kAddHealthCapacity = 5,
  kAddEducationCapacity = 6,
};

struct Command {
  uint64_t tick = 0;
  CommandType type = CommandType::kAddResidents;
  int64_t amount = 0;
  int32_t district = 0;  // target district (kAddResidents)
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
                     int64_t homes, int64_t jobs = 0,
                     DistrictServices services = {}) {
    Sim sim(seed);
    sim.tick_ = tick;
    sim.cohorts_ = std::move(cohorts);
    sim.homes_ = homes > 0 ? homes : 0;
    sim.jobs_ = jobs > 0 ? jobs : 0;
    auto nonneg = [](int64_t v) { return v > 0 ? v : int64_t{0}; };
    sim.services_ = {nonneg(services.food_capacity),
                     nonneg(services.health_capacity),
                     nonneg(services.education_capacity)};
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
  int64_t jobs() const { return jobs_; }
  DistrictServices services() const { return services_; }
  int64_t employed() const {
    int64_t t = 0;
    for (int64_t v : cohorts_.employed) t += v;
    return t;
  }
  // Total monthly wage income, Q32.32 raw (saturated sum).
  int64_t total_income_raw() const {
    __int128 t = 0;
    for (int64_t v : cohorts_.income) t += v;
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  const CohortTable& cohorts() const { return cohorts_; }
  uint64_t state_hash() const;

 private:
  uint64_t seed_;
  uint64_t tick_ = 0;
  CohortTable cohorts_;
  int64_t homes_ = 0;
  int64_t jobs_ = 0;  // available workplaces; monthly step assigns
  DistrictServices services_;  // citywide capacity until per-district
  std::vector<Command> pending_;
};

}  // namespace astivale::sim
