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
  kAddLeisureCapacity = 7,
  kAddSafetyCapacity = 8,
  kAddTransportCapacity = 9,
  kAddGreenCapacity = 10,  // parks/green space (environment)
};

struct Command {
  uint64_t tick = 0;
  CommandType type = CommandType::kAddResidents;
  int64_t amount = 0;
  int32_t district = 0;  // target district (all types, ADR 0004)
};

// Deterministic aggregate sim: authoritative population state is the
// cohort table (snapshot v2, docs/SNAPSHOT_V2.md); population() is
// derived, never stored. Pending commands are not part of a
// snapshot; the caller re-enqueues future commands from the log.
class Sim {
 public:
  explicit Sim(uint64_t seed) : seed_(seed) {}
  // Restore from a verified snapshot (save load, v5 district
  // table). Rows failing invariants are dropped whole (fail
  // closed: a corrupt table never partially restores).
  static Sim restore(uint64_t seed, uint64_t tick, CohortTable cohorts,
                     DistrictTable districts) {
    Sim sim(seed);
    sim.tick_ = tick;
    sim.cohorts_ = std::move(cohorts);
    if (districts.invariants_hold())
      sim.districts_ = std::move(districts);
    return sim;
  }
  // Scalar restore: pre-v5 snapshot migration path only
  // (synthesises the founding district-0 row; see snapshot.hpp).
  static Sim restore(uint64_t seed, uint64_t tick, CohortTable cohorts,
                     int64_t homes, int64_t jobs = 0,
                     DistrictServices services = {}) {
    DistrictTable districts;
    districts.append_row(0);
    auto nonneg = [](int64_t v) { return v > 0 ? v : int64_t{0}; };
    districts.homes[0] = nonneg(homes);
    districts.jobs[0] = nonneg(jobs);
    districts.food_capacity[0] = nonneg(services.food_capacity);
    districts.health_capacity[0] = nonneg(services.health_capacity);
    districts.education_capacity[0] =
        nonneg(services.education_capacity);
    districts.leisure_capacity[0] = nonneg(services.leisure_capacity);
    districts.safety_capacity[0] = nonneg(services.safety_capacity);
    districts.transport_capacity[0] =
        nonneg(services.transport_capacity);
    districts.green_capacity[0] = nonneg(services.green_capacity);
    return restore(seed, tick, std::move(cohorts),
                   std::move(districts));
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
  // Citywide totals are derived sums over districts (ADR 0004).
  int64_t homes() const { return districts_.total_homes(); }
  int64_t jobs() const { return districts_.total_jobs(); }
  DistrictServices services() const {
    return districts_.total_services();
  }
  const DistrictTable& districts() const { return districts_; }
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
  DistrictTable districts_;  // homes/jobs/services per district
  std::vector<Command> pending_;
};

}  // namespace astivale::sim
