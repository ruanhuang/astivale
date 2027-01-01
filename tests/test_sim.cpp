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

  // Cohort monthly step: deterministic, exact accounting, I1-I3.
  auto make_cohorts = [] {
    sim::CohortTable t;
    t.resize(4);
    t.district = {0, 0, 1, 1};
    t.residents = {10000, 333, 0, 77777};
    t.employed = {4500, 100, 0, 30000};
    return t;
  };
  {
    auto t1 = make_cohorts();
    auto t2 = make_cohorts();
    int64_t before = t1.total_residents();
    auto r1 = sim::cohort_monthly_step(&t1, 42, 3600, 12, 8);
    auto r2 = sim::cohort_monthly_step(&t2, 42, 3600, 12, 8);
    assert(r1.applied && r2.applied);
    assert(r1.births == r2.births && r1.deaths == r2.deaths);
    assert(t1.state_hash() == t2.state_hash());
    assert(t1.total_residents() == before + r1.births - r1.deaths);
    assert(t1.invariants_hold());
    assert(r1.births > 0 && r1.deaths > 0);
    // A year of steps stays invariant-clean and accounted.
    for (uint64_t m = 1; m <= 12; ++m) {
      int64_t b = t1.total_residents();
      auto r = sim::cohort_monthly_step(&t1, 42, 3600 * (m + 1), 12, 8);
      assert(r.applied && t1.invariants_hold());
      assert(t1.total_residents() == b + r.births - r.deaths);
    }
    // Hostile rates clamp; broken table fails closed untouched.
    auto t3 = make_cohorts();
    auto r3 = sim::cohort_monthly_step(&t3, 1, 1, INT64_MAX, -5);
    assert(r3.applied && t3.invariants_hold() && r3.deaths == 0);
    t3.employed[0] = t3.residents[0] + 1;
    uint64_t broken_hash = t3.state_hash();
    auto r4 = sim::cohort_monthly_step(&t3, 1, 2, 12, 8);
    assert(!r4.applied && t3.state_hash() == broken_hash);
  }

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

  // Housing capacity caps cohort births in Sim (snapshot v2 wiring):
  // 100 homes -> at most 300 residents however long it runs.
  {
    sim::Sim capped(7);
    capped.enqueue({1, sim::CommandType::kBuildHomes, 100});
    capped.enqueue({1, sim::CommandType::kAddResidents, 299});
    for (int i = 0; i < 3600 * 24; ++i) {
      capped.tick();
      assert(capped.population() <= 300);
      assert(capped.cohorts().invariants_hold());
    }
    assert(capped.population() > 0);
  }
  // Capacity parameter on the cohort step itself: exact accounting.
  {
    sim::CohortTable t;
    t.resize(2);
    t.residents = {100000, 100000};
    t.employed = {50000, 50000};
    auto r = sim::cohort_monthly_step(&t, 3, 3600, 100, 0, 200500);
    assert(r.applied && t.total_residents() <= 200500);
    assert(t.total_residents() == 200000 + r.births - r.deaths);
  }

  std::printf("ALL TESTS PASSED\n");
  return 0;
}
