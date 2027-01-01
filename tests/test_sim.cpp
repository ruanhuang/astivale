#include <cassert>
#include <cstdint>
#include <cstdio>
#include "astivale/sim/sim.hpp"
#include "astivale/sim/cohorts.hpp"

using namespace astivale;

static uint64_t run_scenario() {
  sim::Sim s(42);
  s.enqueue({1, sim::CommandType::kBuildHomes, 1000});
  s.enqueue({1, sim::CommandType::kAddResidents, 500});
  s.enqueue({5000, sim::CommandType::kAddResidents, 2000});
  for (int i = 0; i < 100000; ++i) s.tick();
  std::printf("pop=%lld homes=%lld hash=%016llx\n",
              (long long)s.population(), (long long)s.homes(),
              (unsigned long long)s.state_hash());
  assert(s.homes() == 1000);
  assert(s.population() > 0 && s.population() <= 3000);
  return s.state_hash();
}

int main() {
  // Fixed-point sanity.
  auto a = core::Fixed::from_int(3);
  auto b = core::Fixed::from_raw(core::Fixed::from_int(1).raw / 2);
  assert((a * b).to_int() == 1);
  assert(core::rng_next(7, 0) == core::rng_next(7, 0));
  assert(core::rng_next(7, 0) != core::rng_next(7, 1));
  // Determinism: same seed + commands => same hash, every run.
  uint64_t h1 = run_scenario();
  uint64_t h2 = run_scenario();
  assert(h1 == h2);
  // Cohort table: totals and hash stability.
  sim::CohortTable cohorts;
  cohorts.resize(3);
  cohorts.district = {0, 0, 1};
  cohorts.residents = {100, 250, 50};
  cohorts.employed = {40, 120, 10};
  assert(cohorts.total_residents() == 400);
  assert(cohorts.invariants_hold());
  cohorts.employed[0] = cohorts.residents[0] + 1;  // I3 violation
  assert(!cohorts.invariants_hold());
  cohorts.employed[0] = 40;
  cohorts.residents[1] = -1;
  assert(!cohorts.invariants_hold());
  cohorts.residents[1] = 250;
  assert(cohorts.invariants_hold());
  uint64_t ch = cohorts.state_hash();
  cohorts.residents[1] += 1;
  assert(cohorts.state_hash() != ch);

  // Hostile amounts clamp, never negative/overflow (deterministic).
  sim::Sim hostile(1);
  hostile.enqueue({1, sim::CommandType::kAddResidents, -500});
  hostile.enqueue({1, sim::CommandType::kBuildHomes, -10});
  hostile.tick();
  assert(hostile.population() == 0 && hostile.homes() == 0);
  hostile.enqueue({2, sim::CommandType::kAddResidents, INT64_MAX});
  hostile.enqueue({2, sim::CommandType::kBuildHomes, INT64_MAX});
  hostile.tick();
  assert(hostile.population() > 0 && hostile.homes() > 0);
  assert(hostile.population() <= 4000000000000LL);
  assert(hostile.homes() <= 4000000000000LL);

  std::printf("ALL TESTS PASSED\n");
  return 0;
}
