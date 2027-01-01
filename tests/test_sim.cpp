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

  // District commands: residents land in their district cohort;
  // new districts append deterministically, corrupt ones ignored.
  {
    sim::Sim city(3);
    city.enqueue({1, sim::CommandType::kAddResidents, 100, 0});
    city.enqueue({1, sim::CommandType::kAddResidents, 50, 7});
    city.enqueue({1, sim::CommandType::kAddResidents, 25, 7});
    city.enqueue({1, sim::CommandType::kAddResidents, -10, 9});
    city.enqueue({1, sim::CommandType::kAddResidents, 999, -1});
    city.tick();
    assert(city.population() == 175);
    assert(city.cohorts().size() == 2);
    assert(city.cohorts().district[1] == 7 &&
           city.cohorts().residents[1] == 75);
    assert(city.cohorts().invariants_hold());
    city.enqueue({2, sim::CommandType::kAddResidents, -1000, 7});
    city.tick();
    assert(city.cohorts().residents[1] == 0 && city.population() == 100);
  }
  // Jobs in Sim: monthly step assigns employment from workplaces.
  {
    sim::Sim city(9);
    city.enqueue({1, sim::CommandType::kBuildHomes, 10000});
    city.enqueue({1, sim::CommandType::kAddResidents, 10000});
    city.enqueue({1, sim::CommandType::kAddJobs, 4000});
    for (int i = 0; i < 3600; ++i) city.tick();
    assert(city.jobs() == 4000 && city.employed() == 4000);
    assert(city.cohorts().invariants_hold());
    // Closing workplaces: employed falls at next monthly step.
    city.enqueue({3601, sim::CommandType::kAddJobs, -3500});
    for (int i = 0; i < 3600; ++i) city.tick();
    assert(city.jobs() == 500 && city.employed() == 500);
    // Hostile job amounts clamp like homes/residents.
    city.enqueue({7201, sim::CommandType::kAddJobs, INT64_MAX});
    city.tick();
    assert(city.jobs() > 0 && city.jobs() <= 4000000000000LL);
    city.enqueue({7202, sim::CommandType::kAddJobs, INT64_MIN});
    city.tick();
    assert(city.jobs() == 0);
  }
  // Employment assignment: exact conservation, participation cap.
  {
    auto t = make_cohorts();  // 88110 residents
    auto r = sim::assign_employment(&t, 40000, 600);
    assert(r.applied && r.assigned == 40000 && t.invariants_hold());
    int64_t sum = 0; for (int64_t e : t.employed) sum += e;
    assert(sum == 40000);
    // Jobs beyond participation cap at floor(88110*0.6)=52866.
    auto r2 = sim::assign_employment(&t, INT64_MAX, 600);
    assert(r2.applied && r2.assigned == 52866 && t.invariants_hold());
    // Zero/negative jobs and participation; hostile clamps.
    assert(sim::assign_employment(&t, -5, 600).assigned == 0);
    assert(sim::assign_employment(&t, 1000, -1).assigned == 0);
    auto r3 = sim::assign_employment(&t, 1000, INT64_MAX);
    assert(r3.applied && r3.assigned == 1000);
    // Deterministic: same input, same hash.
    auto a = make_cohorts(); auto b = make_cohorts();
    sim::assign_employment(&a, 12345, 550);
    sim::assign_employment(&b, 12345, 550);
    assert(a.state_hash() == b.state_hash());
    // Broken table fails closed untouched; empty table ok.
    a.employed[0] = a.residents[0] + 1;
    uint64_t bh = a.state_hash();
    assert(!sim::assign_employment(&a, 10, 500).applied);
    assert(a.state_hash() == bh);
    sim::CohortTable empty; empty.resize(2);
    auto re = sim::assign_employment(&empty, 10, 500);
    assert(re.applied && re.assigned == 0);
  }

  // Inter-district transfer: exact conservation, fail closed.
  {
    auto t = make_cohorts();  // districts 0,0,1,1; 88110 residents
    int64_t emp_before = 0;
    for (int64_t e : t.employed) emp_before += e;
    auto r = sim::cohort_transfer(&t, 1, 0, 50000);
    assert(r.applied && r.moved == 50000 && t.invariants_hold());
    assert(t.total_residents() == 88110);
    int64_t emp_after = 0;
    for (int64_t e : t.employed) emp_after += e;
    assert(emp_after == emp_before);
    // New district appends; over-ask moves only what exists.
    auto r2 = sim::cohort_transfer(&t, 0, 9, INT64_MAX);
    assert(r2.applied && t.invariants_hold());
    assert(t.total_residents() == 88110);
    assert(t.district.back() == 9 && t.residents.back() == r2.moved);
    // No-ops: same district, zero/negative, unknown source.
    uint64_t h = t.state_hash();
    assert(!sim::cohort_transfer(&t, 9, 9, 10).applied);
    assert(!sim::cohort_transfer(&t, 9, 0, 0).applied);
    assert(!sim::cohort_transfer(&t, -1, 0, 10).applied);
    auto r3 = sim::cohort_transfer(&t, 12345, 0, 10);
    assert(r3.applied && r3.moved == 0);
    assert(t.state_hash() == h);
    // Broken table untouched.
    t.employed[0] = t.residents[0] + 1;
    uint64_t bh = t.state_hash();
    assert(!sim::cohort_transfer(&t, 9, 0, 10).applied);
    assert(t.state_hash() == bh);
  }
  // District totals: derived, sorted, sums match the table.
  {
    auto t = make_cohorts();
    auto totals = sim::district_totals(t);
    assert(totals.size() == 2);
    assert(totals[0].district == 0 && totals[0].residents == 10333);
    assert(totals[1].district == 1 && totals[1].residents == 77777);
    assert(totals[0].employed + totals[1].employed == 34600);
    t.employed[0] = t.residents[0] + 1;
    assert(sim::district_totals(t).empty());
  }
  // Property: random deterministic op sequences (monthly step,
  // employment, transfer) never break invariants or accounting.
  {
    auto t = make_cohorts();
    for (uint64_t step = 0; step < 200; ++step) {
      uint64_t r = core::rng_next(1234, step);
      int64_t before = t.total_residents();
      switch (r % 3) {
        case 0: {
          auto res = sim::cohort_monthly_step(
              &t, 99, step * 3600, int64_t(r % 30), int64_t(r % 20));
          assert(res.applied);
          assert(t.total_residents() == before + res.births - res.deaths);
          break;
        }
        case 1: {
          auto res = sim::assign_employment(
              &t, int64_t(r % 60000), int64_t(300 + r % 700));
          assert(res.applied && t.total_residents() == before);
          break;
        }
        default: {
          auto res = sim::cohort_transfer(
              &t, int32_t(r % 4), int32_t((r >> 8) % 4),
              int64_t(r % 5000));
          if (res.applied) assert(t.total_residents() == before);
          break;
        }
      }
      assert(t.invariants_hold());
    }
  }
  std::printf("ALL TESTS PASSED\n");
  return 0;
}
