// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <thread>
#include <utility>
#include "astivale/sim/sim.hpp"
#include "astivale/sim/cohorts.hpp"
#include "astivale/sim/budget.hpp"
#include "astivale/sim/condition.hpp"
#include "astivale/sim/congestion.hpp"
#include "astivale/sim/transit.hpp"
#include "astivale/sim/goods.hpp"
#include "astivale/sim/player_tools.hpp"
#include "astivale/sim/tool_palette.hpp"
#include "astivale/sim/game_clock.hpp"
#include "astivale/sim/construction.hpp"
#include "astivale/sim/geography.hpp"
#include "astivale/sim/hud.hpp"
#include "astivale/sim/land_value.hpp"
#include "astivale/sim/expansion.hpp"
#include "astivale/sim/objectives.hpp"
#include "astivale/sim/placement.hpp"
#include "astivale/sim/roads.hpp"
#include "astivale/sim/pollution.hpp"
#include "astivale/sim/utilities.hpp"
#include "astivale/sim/zoning.hpp"
#include "astivale/sim/snapshot.hpp"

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

  // Age-band demography: births only from fertile bands into
  // band 0 (same district/income), deaths concentrate in band 5.
  {
    sim::CohortTable t;
    t.resize(6);
    for (int32_t b = 0; b < 6; ++b) {
      t.age_band[b] = b;
      t.residents[b] = 100000;
    }
    auto r = sim::cohort_monthly_step(&t, 42, 3600, 100, 100);
    assert(r.applied && t.invariants_hold());
    assert(t.total_residents() == 600000 + r.births - r.deaths);
    // Newborns joined the existing band-0 row; no new rows.
    assert(t.size() == 6);
    assert(t.residents[0] > 100000);          // births landed here
    assert(t.residents[1] > 98500);           // safest band
    assert(t.residents[5] < 70000);           // mortality concentrated
    assert(t.residents[5] < t.residents[4]);
    assert(t.residents[4] < t.residents[2]);
    std::printf("demography births=%lld deaths=%lld band0=%lld "
                "band5=%lld\n",
                (long long)r.births, (long long)r.deaths,
                (long long)t.residents[0], (long long)t.residents[5]);
    // Elderly-only and children-only tables produce no births.
    for (int32_t band : {0, 1, 5}) {
      sim::CohortTable only;
      only.resize(1);
      only.age_band[0] = band;
      only.residents[0] = 50000;
      auto rr = sim::cohort_monthly_step(&only, 7, 3600, 100, 0);
      assert(rr.applied && rr.births == 0 && only.size() == 1);
      assert(only.total_residents() == 50000);
    }
    // Newborn cell is created once per (district, income) and
    // reused next month; newborns are never employed.
    sim::CohortTable parents;
    parents.resize(1);
    parents.district[0] = 3;
    parents.age_band[0] = 2;
    parents.income_band[0] = 4;
    parents.residents[0] = 100000;
    parents.employed[0] = 80000;
    auto p1 = sim::cohort_monthly_step(&parents, 9, 3600, 100, 0);
    assert(p1.applied && p1.births > 0 && parents.size() == 2);
    assert(parents.district[1] == 3 && parents.age_band[1] == 0 &&
           parents.income_band[1] == 4);
    assert(parents.residents[1] == p1.births);
    assert(parents.employed[1] == 0);
    auto p2 = sim::cohort_monthly_step(&parents, 9, 7200, 100, 0);
    assert(p2.applied && parents.size() == 2);
    assert(parents.residents[1] == p1.births + p2.births);
    assert(sim::birth_weight_per_mille_for_age_band(9) == 0);
    assert(sim::death_weight_per_mille_for_age_band(-1) == 0);
  }

  // Demography property test: random tables, 24 months each,
  // exact accounting every month, invariants hold, and no
  // duplicate (district, age, income) cell is ever created by
  // newborn placement.
  {
    for (uint64_t trial = 0; trial < 40; ++trial) {
      sim::CohortTable t;
      const size_t rows = 1 + core::rng_next(777, trial) % 24;
      t.resize(rows);
      for (size_t i = 0; i < rows; ++i) {
        uint64_t r = core::rng_next(888, trial * 64 + i);
        t.district[i] = static_cast<int32_t>(r % 4);
        t.age_band[i] = static_cast<int32_t>((r >> 8) % 6);
        t.income_band[i] = static_cast<int32_t>((r >> 16) % 5);
        t.residents[i] = static_cast<int64_t>((r >> 24) % 50000);
        t.employed[i] = t.residents[i] / 3;
      }
      // Dedupe initial cells so the no-duplicate check is fair:
      // merge rows sharing a cell into the first such row.
      for (size_t i = 0; i < t.size(); ++i)
        for (size_t j = i + 1; j < t.size(); ++j)
          if (t.district[j] == t.district[i] &&
              t.age_band[j] == t.age_band[i] &&
              t.income_band[j] == t.income_band[i]) {
            t.residents[i] += t.residents[j];
            t.employed[i] += t.employed[j];
            t.residents[j] = 0;
            t.employed[j] = 0;
            t.district[j] = 1000 + static_cast<int32_t>(j);
          }
      assert(t.invariants_hold());
      for (uint64_t m = 1; m <= 24; ++m) {
        const int64_t before = t.total_residents();
        const int64_t cap =
            (trial % 3 == 0) ? before + 1000 : -1;
        auto r = sim::cohort_monthly_step(
            &t, 1000 + trial, m * 3600, 30, 25, cap);
        assert(r.applied && t.invariants_hold());
        assert(t.total_residents() ==
               before + r.births - r.deaths);
        if (cap >= 0) assert(t.total_residents() <= cap);
        for (size_t i = 0; i < t.size(); ++i)
          for (size_t j = i + 1; j < t.size(); ++j)
            assert(!(t.district[i] == t.district[j] &&
                     t.age_band[i] == t.age_band[j] &&
                     t.income_band[i] == t.income_band[j]));
      }
    }
    std::printf("demography property ok (40 tables x 24 months)\n");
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
  // Homes are funded but queued (ADR 0008): nothing instant.
  assert(hostile.population() > 0 && hostile.homes() == 0);
  assert(hostile.queued_units() == 25000);
  assert(hostile.population() <= 4000000000000LL);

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
    // Jobs take 2 months (ADR 0008): half landed month 1.
    assert(city.jobs() == 2000 && city.employed() == 2000);
    assert(city.cohorts().invariants_hold());
    // Closing workplaces demolishes built units instantly;
    // the queued remainder still lands month 2 (cancel is
    // ADR 0008 slice 3).
    city.enqueue({3601, sim::CommandType::kAddJobs, -3500});
    for (int i = 0; i < 3600; ++i) city.tick();
    assert(city.jobs() == 2000 && city.employed() == 2000);
    // Hostile job amounts queue only affordable units.
    city.enqueue({7201, sim::CommandType::kAddJobs, INT64_MAX});
    city.tick();
    assert(city.jobs() == 2000 && city.queued_units() > 0);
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

  // Logistic LUT (plan 11.4): exact at 0, monotonic, symmetric,
  // clamped outside [-8, 8], never 0 or 1.
  {
    using core::Fixed;
    assert(core::logistic_fixed(Fixed::from_int(0)).raw ==
           (int64_t{1} << 31));
    int64_t prev = -1;
    for (int64_t xm = -12000; xm <= 12000; xm += 137) {
      int64_t raw = static_cast<int64_t>(
          (static_cast<__int128>(xm) << Fixed::kFracBits) / 1000);
      int64_t v = core::logistic_fixed(Fixed::from_raw(raw)).raw;
      assert(v > 0 && v < (int64_t{1} << 32));
      assert(v >= prev);
      prev = v;
      int64_t mirror = core::logistic_fixed(Fixed::from_raw(-raw)).raw;
      int64_t sum = v + mirror;
      int64_t one = int64_t{1} << 32;
      assert(sum > one - 4096 && sum < one + 4096);
    }
    assert(core::logistic_fixed(Fixed::from_int(100)).raw ==
           core::logistic_fixed(Fixed::from_int(8)).raw);
    assert(core::logistic_fixed(Fixed::from_int(-100)).raw ==
           core::logistic_fixed(Fixed::from_int(-8)).raw);
  }
  // External migration (plan 11.4): utility gap drives both
  // flows, exact accounting vs the outside account, vacant cap,
  // new district seeded by immigration, determinism, fail-closed.
  {
    auto make = [] {
      sim::CohortTable t;
      t.resize(2);
      t.district = {0, 1};
      t.residents = {100000, 50000};
      t.employed = {60000, 30000};
      return t;
    };
    // Attractive district: many arrive, few leave.
    sim::CohortTable hi = make();
    auto r_hi = sim::external_migration(&hi, 7, 3600, 0, 20000, 1000, 50, 500);
    assert(r_hi.applied && hi.invariants_hold());
    assert(hi.total_residents() == 150000 + r_hi.immigrants - r_hi.emigrants);
    assert(r_hi.immigrants > 8000 && r_hi.immigrants <= 20000);
    assert(r_hi.emigrants < 200);
    // Unattractive district: reverse.
    sim::CohortTable lo = make();
    auto r_lo = sim::external_migration(&lo, 7, 3600, 0, 20000, -1000, 50, 500);
    assert(r_lo.applied && lo.invariants_hold());
    assert(lo.total_residents() == 150000 + r_lo.immigrants - r_lo.emigrants);
    assert(r_lo.emigrants > 4000 && r_lo.immigrants < 200);
    // Other district untouched in both.
    assert(hi.residents[1] == 50000 && lo.residents[1] == 50000);
    // Determinism: same seed/tick => identical table.
    sim::CohortTable hi2 = make();
    auto r_hi2 = sim::external_migration(&hi2, 7, 3600, 0, 20000, 1000, 50, 500);
    assert(r_hi2.immigrants == r_hi.immigrants &&
           r_hi2.emigrants == r_hi.emigrants);
    assert(hi2.state_hash() == hi.state_hash());
    // New empty district receives first residents via vacant homes.
    sim::CohortTable fresh = make();
    auto r_new = sim::external_migration(&fresh, 7, 3600, 5, 1000, 1000, 50, 500);
    assert(r_new.applied && r_new.immigrants > 400 && r_new.emigrants == 0);
    auto totals = sim::district_totals(fresh);
    assert(totals.size() == 3 && totals[2].district == 5 &&
           totals[2].residents == r_new.immigrants);
    // No vacant homes => no immigration, emigration still works.
    sim::CohortTable full = make();
    auto r_full = sim::external_migration(&full, 7, 3600, 0, 0, 1000, 50, 500);
    assert(r_full.applied && r_full.immigrants == 0);
    // Fail closed: negative district/vacant, broken table.
    sim::CohortTable bad = make();
    assert(!sim::external_migration(&bad, 7, 1, -1, 100, 0, 50, 500).applied);
    assert(!sim::external_migration(&bad, 7, 1, 0, -5, 0, 50, 500).applied);
    bad.employed[0] = bad.residents[0] + 1;
    assert(!sim::external_migration(&bad, 7, 1, 0, 100, 0, 50, 500).applied);
    assert(bad.residents[0] == 100000);
    // Immigrants distribute over (age, income) cells (ADR
    // 0005 slice 3): exact total, working-age heavy, no
    // duplicate cell rows, other district untouched, repeated
    // month reuses rows.
    {
      for (int64_t n : {0, 1, 7, 1000, 12345}) {
        int64_t sum = 0;
        for (int64_t v : sim::immigrant_distribution_shares(n))
          sum += v;
        assert(sum == (n > 0 ? n : 0));
      }
      auto sh = sim::immigrant_distribution_shares(10000);
      int64_t age_tot[6] = {};
      for (int a = 0; a < 6; ++a)
        for (int i = 0; i < 5; ++i) age_tot[a] += sh[a * 5 + i];
      assert(age_tot[0] == 1000 && age_tot[2] == 3500 &&
             age_tot[5] == 500);
    }
    sim::CohortTable split;
    split.resize(2);
    split.district = {0, 1};
    split.residents = {40000, 5000};
    auto r_sp = sim::external_migration(&split, 7, 3600, 0, 20000,
                                        1000, 0, 500);
    assert(r_sp.applied && r_sp.emigrants == 0 &&
           r_sp.immigrants > 8000);
    assert(split.total_residents() == 45000 + r_sp.immigrants);
    // District 1 row untouched (still index 1; new rows append).
    assert(split.residents[1] == 5000);
    // No duplicate (district, age, income) cell in district 0.
    for (size_t i = 0; i < split.size(); ++i)
      for (size_t j = i + 1; j < split.size(); ++j)
        assert(!(split.district[i] == 0 && split.district[j] == 0 &&
                 split.age_band[i] == split.age_band[j] &&
                 split.income_band[i] == split.income_band[j]));
    const size_t rows_after_first = split.size();
    auto r_sp2 = sim::external_migration(&split, 7, 7200, 0, 20000,
                                         1000, 0, 500);
    assert(r_sp2.applied && r_sp2.immigrants > 0);
    assert(split.size() == rows_after_first);  // rows reused
    std::printf("immigrant cells rows=%zu in=%lld\n",
                rows_after_first, (long long)r_sp.immigrants);
    std::printf("migration hi in=%lld out=%lld lo in=%lld out=%lld\n",
                (long long)r_hi.immigrants, (long long)r_hi.emigrants,
                (long long)r_lo.immigrants, (long long)r_lo.emigrants);
  }
  // Aging transition (ADR 0005 slice 4): exact conservation,
  // band 5 absorbing, destination rows reused, deterministic,
  // broken table fails closed.
  {
    sim::CohortTable t;
    t.append_row(0, 0, 2);
    t.append_row(0, 2, 2);
    t.append_row(0, 5, 2);
    t.append_row(1, 2, 4);
    t.residents = {6000, 20400, 1000, 2040};
    t.employed = {0, 10200, 50, 1020};
    const int64_t before = t.total_residents();
    auto r = sim::cohort_age_transition(&t, 42, 3600);
    assert(r.applied && r.moved > 0 && t.invariants_hold());
    assert(t.total_residents() == before);
    int64_t employed_total = 0;
    for (int64_t e : t.employed) employed_total += e;
    assert(employed_total == 11270);
    // Band 0 (width 60): ~100 of 6000 moved to a new band-1 row.
    assert(t.residents[0] < 6000 && t.residents[0] > 5800);
    bool found_band1 = false, found_band3 = false;
    for (size_t i = 0; i < t.size(); ++i) {
      if (t.district[i] == 0 && t.age_band[i] == 1 &&
          t.income_band[i] == 2)
        found_band1 = t.residents[i] > 0;
      if (t.district[i] == 0 && t.age_band[i] == 3 &&
          t.income_band[i] == 2)
        found_band3 = t.residents[i] > 0;
    }
    assert(found_band1 && found_band3);
    // Determinism + row reuse on a second month.
    sim::CohortTable t2;
    t2.append_row(0, 0, 2); t2.append_row(0, 2, 2);
    t2.append_row(0, 5, 2); t2.append_row(1, 2, 4);
    t2.residents = {6000, 20400, 1000, 2040};
    t2.employed = {0, 10200, 50, 1020};
    sim::cohort_age_transition(&t2, 42, 3600);
    assert(t2.state_hash() == t.state_hash());
    const size_t rows = t.size();
    sim::cohort_age_transition(&t, 42, 7200);
    assert(t.size() == rows && t.total_residents() == before);
    t.age_band[0] = 9;
    const int64_t snap = t.residents[0];
    assert(!sim::cohort_age_transition(&t, 42, 10800).applied);
    assert(t.residents[0] == snap);
    std::printf("aging moved=%lld rows=%zu\n",
                (long long)r.moved, rows);
  }

  // Sim monthly migration wiring: homes seed an empty city;
  // a city with no homes/jobs loses people to emigration.
  {
    sim::Sim town(42);
    town.enqueue({1, sim::CommandType::kBuildHomes, 1000});
    for (int i = 0; i < 3600; ++i) town.tick();
    assert(town.population() > 0 && town.population() <= 3000);
    sim::Sim empty(42);
    empty.enqueue({1, sim::CommandType::kAddResidents, 10000});
    for (int i = 0; i < 3600; ++i) empty.tick();
    // Deaths alone (8/1000) would leave ~9920+births; emigration
    // at utility -500 must pull it clearly below that.
    assert(empty.population() < 9900);
    std::printf("sim migration town pop=%lld homeless pop=%lld\n",
                (long long)town.population(),
                (long long)empty.population());
  }

  // Wage income: exact employed*wage, saturation, fail-closed;
  // Sim monthly wiring pays employed residents.
  {
    sim::CohortTable t;
    t.resize(3);
    t.district = {0, 0, 1};
    t.residents = {1000, 500, 10};
    t.employed = {600, 0, 10};
    int64_t wage = int64_t{1500} << 32;
    int64_t total = sim::assign_income(&t, wage);
    assert(t.income[0] == 600 * wage && t.income[1] == 0 &&
           t.income[2] == 10 * wage);
    assert(total == 610 * wage && t.invariants_hold());
    assert(sim::assign_income(&t, -5) == 0 && t.income[0] == 0);
    t.employed[0] = INT64_MAX / 2;
    t.residents[0] = INT64_MAX / 2;
    assert(sim::assign_income(&t, wage) == INT64_MAX);
    assert(t.income[0] == INT64_MAX && t.invariants_hold());
    t.employed[0] = t.residents[0] + 1;
    int64_t before = t.income[0];
    assert(sim::assign_income(&t, wage) == 0 && t.income[0] == before);

    sim::Sim city(42);
    city.enqueue({1, sim::CommandType::kBuildHomes, 1000});
    city.enqueue({1, sim::CommandType::kAddResidents, 500});
    city.enqueue({1, sim::CommandType::kAddJobs, 1500});
    for (int i = 0; i < 3600; ++i) city.tick();
    assert(city.employed() > 0);
    assert(city.total_income_raw() ==
           city.employed() * (int64_t{1500} << 32));
  }
  // District utility from needs s_k (plan 11.3/11.4): neutral
  // 500, extremes exact, housing weight, hostile inputs clamp,
  // monotonic in every need.
  {
    sim::DistrictNeeds n;
    assert(sim::district_utility_milli(n) == 500);
    n = {0, 0, 0, 0, 0, 0, 0, 0};
    assert(sim::district_utility_milli(n) == 0);
    n = {1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000};
    assert(sim::district_utility_milli(n) == 1000);
    n = {1000, 0, 0, 0, 0, 0, 0, 0};
    assert(sim::district_utility_milli(n) == 250);  // housing w=250
    n = {999999, -5, 500, 500, 500, 500, 500, 500};
    int64_t u = sim::district_utility_milli(n);
    assert(u >= 0 && u <= 1000);
    sim::DistrictNeeds lo, hi;
    hi.health = 1000;
    assert(sim::district_utility_milli(hi) >
           sim::district_utility_milli(lo));
  }
  // Per-income-band utility weights (ADR 0005 slice 2b): every
  // set sums to 1000, band 2 is the original set, low bands
  // value housing/food over leisure/education vs high bands,
  // invalid band neutral, resident-weighted average exact.
  {
    for (int32_t band = 0; band <= 4; ++band) {
      int64_t sum = 0;
      for (int64_t w : sim::utility_weights_for_income_band(band))
        sum += w;
      assert(sum == 1000);
      sim::DistrictNeeds full{1000, 1000, 1000, 1000,
                              1000, 1000, 1000, 1000};
      assert(sim::district_utility_milli_for_income_band(
                 full, band) == 1000);
      sim::DistrictNeeds zero{0, 0, 0, 0, 0, 0, 0, 0};
      assert(sim::district_utility_milli_for_income_band(
                 zero, band) == 0);
    }
    sim::DistrictNeeds n;
    assert(sim::district_utility_milli_for_income_band(n, 2) ==
           sim::district_utility_milli(n));
    assert(sim::district_utility_milli_for_income_band(n, 5) ==
           500);
    assert(sim::district_utility_milli_for_income_band(n, -1) ==
           500);
    // Housing-only district: low band happier than high band.
    sim::DistrictNeeds housing_only{1000, 0, 0, 0, 0, 0, 0, 0};
    assert(sim::district_utility_milli_for_income_band(
               housing_only, 0) == 300);
    assert(sim::district_utility_milli_for_income_band(
               housing_only, 4) == 200);
    // Leisure/education-only: high band happier.
    sim::DistrictNeeds amenity{0, 0, 0, 1000, 1000, 0, 0, 1000};
    assert(sim::district_utility_milli_for_income_band(
               amenity, 4) >
           sim::district_utility_milli_for_income_band(amenity, 0));
    // Resident-weighted: 300 low + 100 high in district 0,
    // other district ignored, empty district = middle band.
    sim::CohortTable t;
    t.append_row(0, 2, 0);
    t.append_row(0, 2, 4);
    t.append_row(1, 2, 4);
    t.residents = {300, 100, 9999};
    // (300*300 + 100*200) / 400 = 275 exactly.
    assert(sim::district_utility_milli_resident_weighted(
               housing_only, t, 0) == 275);
    assert(sim::district_utility_milli_resident_weighted(
               housing_only, t, 7) == 250);
    assert(sim::district_utility_milli_resident_weighted(
               housing_only, t, -1) == -1);
    t.income_band[0] = 9;  // broken table fails closed
    assert(sim::district_utility_milli_resident_weighted(
               housing_only, t, 0) == -1);
    std::printf("utility weights band0 housing=300 band4=200 "
                "weighted=275\n");

  // Occupancy housing need (slice 6z): spacious 1000, full
  // 700, overcrowded decays, no homes 0, hostile clamps.
  {
    assert(sim::housing_need_milli(0, 3000) == 1000);
    assert(sim::housing_need_milli(1500, 3000) == 1000);
    assert(sim::housing_need_milli(2250, 3000) == 850);
    assert(sim::housing_need_milli(3000, 3000) == 700);
    assert(sim::housing_need_milli(6000, 3000) == 350);
    assert(sim::housing_need_milli(12000, 3000) == 175);
    assert(sim::housing_need_milli(100, 0) == 0);
    assert(sim::housing_need_milli(0, 0) == 0);
    assert(sim::housing_need_milli(-5, 3000) == 1000);
    assert(sim::housing_need_milli(100, -3) == 0);
    int64_t prev = 1001;
    for (int64_t r = 0; r <= 9000; r += 137) {
      const int64_t h = sim::housing_need_milli(r, 3000);
      assert(h >= 0 && h <= 1000 && h <= prev);
      prev = h;
    }
    std::printf("housing need empty=1000 full=700 2x=350\n");
    // Slice 8k housing-ceiling audit [GT]: capacity is
    // homes*3; the paced megacity (pop 1081053, homes
    // 470070, 76.7% occupancy) reads housing 841, so the
    // ceiling is occupancy-priced, not a hard cap.
    // Building homes a third ahead lifts housing to 956
    // (+28 utility at band-2 weight 250); doubling homes
    // hits the spacious cap 1000. Curve exacts: 60% 940,
    // 80% 820. Accept the curve: homes-ahead is the
    // lever, no redesign.
    assert(sim::housing_need_milli(1081053, 470070 * 3) == 841);
    assert(sim::housing_need_milli(1081053, 626760 * 3) == 956);
    assert(sim::housing_need_milli(1081053, 940140 * 3) == 1000);
    assert(sim::housing_need_milli(1800, 3000) == 940);
    assert(sim::housing_need_milli(2400, 3000) == 820);
    std::printf("housing ceiling paced=841 homes+33%%=956\n");
  }
  }
  // Per-district built state (ADR 0004): homes/jobs/services
  // honour the command district; only the district with homes
  // and services grows, the unserved district stagnates or
  // shrinks; deterministic. Negative-district builds and
  // closing nonexistent state create nothing.
  {
    auto run = [](bool serve_d1) {
      sim::Sim city(42);
      city.enqueue({1, sim::CommandType::kBuildHomes, 2000, 0});
      city.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
      city.enqueue({1, sim::CommandType::kAddResidents, 500, 1});
      city.enqueue({1, sim::CommandType::kAddJobs, 3000, 0});
      if (serve_d1) {
        city.enqueue({1, sim::CommandType::kBuildHomes, 2000, 1});
        city.enqueue({1, sim::CommandType::kAddJobs, 3000, 1});
        city.enqueue(
            {1, sim::CommandType::kAddFoodCapacity, 6000, 1});
        city.enqueue(
            {1, sim::CommandType::kAddHealthCapacity, 6000, 1});
        city.enqueue(
            {1, sim::CommandType::kAddEducationCapacity, 6000, 1});
      }
      city.enqueue({1, sim::CommandType::kBuildHomes, 999, -1});
      city.enqueue({1, sim::CommandType::kBuildHomes, -50, 7});
      for (int i = 0; i < 3600 * 6; ++i) city.tick();
      return city;
    };
    sim::Sim bare = run(false);
    sim::Sim bare2 = run(false);
    auto totals = sim::district_totals(bare.cohorts());
    assert(totals.size() == 2);
    assert(totals[0].residents > 500);   // housed district grows
    assert(totals[1].residents <= 500);  // no homes: stagnates
    assert(bare.homes() == 2000 && bare.jobs() == 3000);
    assert(bare.districts().size() == 1);  // no phantom rows
    assert(bare.state_hash() == bare2.state_hash());
    sim::Sim served = run(true);
    auto st = sim::district_totals(served.cohorts());
    assert(st[1].residents > 500);  // serviced district grows
    assert(served.homes() == 4000 &&
           served.services().food_capacity == 6000);
    assert(served.districts().invariants_hold());
    std::printf("per-district bare d0=%lld d1=%lld served d1=%lld\n",
                (long long)totals[0].residents,
                (long long)totals[1].residents,
                (long long)st[1].residents);
  }
  // Service coverage -> needs s_k (plan 11.3): exact shares,
  // saturation, empty district unpenalised, hostile clamps,
  // utility monotonic in coverage.
  {
    assert(sim::service_coverage_milli(2000, 4000) == 500);
    assert(sim::service_coverage_milli(4000, 4000) == 1000);
    assert(sim::service_coverage_milli(999999, 10) == 1000);
    assert(sim::service_coverage_milli(0, 4000) == 0);
    assert(sim::service_coverage_milli(-5, 4000) == 0);
    assert(sim::service_coverage_milli(0, 0) == 1000);
    assert(sim::service_coverage_milli(100, -1) == 1000);
    sim::DistrictServices none;
    sim::DistrictNeeds bare =
        sim::needs_from_services(500, none, 4000);
    assert(bare.food == 0 && bare.health == 0 &&
           bare.education == 0 && bare.leisure == 0 &&
           bare.safety == 0 && bare.transport == 0 &&
           bare.environment == 0);
    sim::DistrictServices full{4000, 4000, 4000};
    sim::DistrictNeeds served =
        sim::needs_from_services(500, full, 4000);
    assert(served.food == 1000 && served.health == 1000 &&
           served.education == 1000);
    // All seven service needs live from capacity.
    sim::DistrictServices all{4000, 4000, 4000, 2000, 1000, 4000,
                              0};
    sim::DistrictNeeds live =
        sim::needs_from_services(500, all, 4000);
    assert(live.leisure == 500 && live.safety == 250 &&
           live.transport == 1000 && live.environment == 0);
    assert(sim::district_utility_milli(served) >
           sim::district_utility_milli(bare));
    // Halving capacity never raises utility.
    sim::DistrictServices half{2000, 2000, 2000};
    int64_t u_half = sim::district_utility_milli(
        sim::needs_from_services(500, half, 4000));
    assert(u_half >= sim::district_utility_milli(bare) &&
           u_half <= sim::district_utility_milli(served));
  }
  // Service quality tiers (derived HUD tier, utility unchanged):
  // exact boundaries, surplus at 150%, empty/hostile clamps,
  // worst-tier bottleneck in summaries.
  {
    assert(sim::service_quality_tier(0, 4000) == 0);
    assert(sim::service_quality_tier(-5, 4000) == 0);
    assert(sim::service_quality_tier(1999, 4000) == 1);
    assert(sim::service_quality_tier(2000, 4000) == 2);
    assert(sim::service_quality_tier(3999, 4000) == 2);
    assert(sim::service_quality_tier(4000, 4000) == 3);
    assert(sim::service_quality_tier(5999, 4000) == 3);
    assert(sim::service_quality_tier(6000, 4000) == 4);
    assert(sim::service_quality_tier(INT64_MAX, 4000) == 4);
    assert(sim::service_quality_tier(100, 0) == 3);
    assert(sim::service_quality_tier(0, 0) == 0);
    sim::DistrictServices mixed{6000, 4000, 2000, 1000, 0, 4000,
                                6000};
    sim::DistrictServiceTiers tiers =
        sim::service_tiers_of(mixed, 4000);
    assert(tiers.food == 4 && tiers.health == 3 &&
           tiers.education == 2 && tiers.leisure == 1 &&
           tiers.safety == 0 && tiers.transport == 3 &&
           tiers.environment == 4 && tiers.worst() == 0);
    std::printf("service tiers worst=%lld food=%lld\n",
                (long long)tiers.worst(), (long long)tiers.food);
  }
  // Services wired into migration utility: identical cities,
  // the one with full food/health/education coverage attracts
  // strictly more residents over a year; deterministic.
  {
    auto run = [](bool services) {
      sim::Sim city(42);
      city.enqueue({1, sim::CommandType::kBuildHomes, 2000});
      city.enqueue({1, sim::CommandType::kAddResidents, 500});
      city.enqueue({1, sim::CommandType::kAddJobs, 3000});
      if (services) {
        city.enqueue({1, sim::CommandType::kAddFoodCapacity, 6000});
        city.enqueue({1, sim::CommandType::kAddHealthCapacity, 6000});
        city.enqueue(
            {1, sim::CommandType::kAddEducationCapacity, 6000});
      }
      for (int i = 0; i < 3600 * 12; ++i) city.tick();
      return city;
    };
    sim::Sim bare = run(false);
    sim::Sim served = run(true);
    sim::Sim served2 = run(true);
    assert(served.population() > bare.population());
    assert(served.state_hash() == served2.state_hash());
    assert(served.services().food_capacity == 6000);
    std::printf("services pop bare=%lld served=%lld\n",
                (long long)bare.population(),
                (long long)served.population());
  }
  // Hostile service commands clamp: negative capacity floors
  // at 0, huge capacity saturates coverage (never negative
  // utility), closing services is exact.
  {
    sim::Sim city(42);
    city.enqueue({1, sim::CommandType::kBuildHomes, 1000});
    city.enqueue({1, sim::CommandType::kAddResidents, 500});
    city.enqueue({1, sim::CommandType::kAddFoodCapacity, -999});
    city.enqueue(
        {1, sim::CommandType::kAddHealthCapacity, INT64_MAX});
    city.enqueue({1, sim::CommandType::kAddEducationCapacity, 700});
    city.enqueue({2, sim::CommandType::kAddEducationCapacity, -700});
    for (int i = 0; i < 3600; ++i) city.tick();
    assert(city.services().food_capacity == 0);
    // Construction costs (x5): homes 1000x20 spent
    // first, health INT64_MAX builds only affordable
    // units: (500000-20000)/60 = 8000, treasury 0, so
    // education 700 builds nothing. Health takes 6
    // months: month 1 lands floor(8000*167/1000)=1336.
    assert(city.services().health_capacity == 1336);
    assert(city.queued_units() == 500 + 6664);
    assert(city.last_construction().built == 0 &&
           city.last_construction().queued == 0);
    assert(city.services().education_capacity == 0);
    assert(city.cohorts().invariants_hold());
    assert(sim::service_coverage_milli(INT64_MAX, 500) == 1000);
  }
  // District summaries join cohorts + built state, sorted,
  // union of both tables, utility reflects services/housing.
  {
    sim::Sim city(42);
    city.enqueue({1, sim::CommandType::kBuildHomes, 1000, 1});
    city.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
    city.enqueue({1, sim::CommandType::kAddFoodCapacity, 500, 0});
    city.enqueue({1, sim::CommandType::kAddHealthCapacity, 500, 0});
    city.enqueue(
        {1, sim::CommandType::kAddEducationCapacity, 500, 0});
    city.tick();
    auto sums = sim::district_summaries(
        city.cohorts(), city.districts(), 1000,
        &city.construction_queue());
    assert(sums.size() == 2);
    assert(sums[0].queued_units == 1500 &&
           sums[1].queued_units == 1000);
    // Builds are queued, not built (ADR 0008): summaries
    // show zero capacity, the district rows still exist.
    assert(sums[0].district == 0 && sums[0].residents == 500 &&
           sums[0].homes == 0 &&
           sums[0].services.food_capacity == 0);
    assert(city.queued_units() == 2500);
    // Unemployment from age bands: founding band 2 -> 850 per
    // mille of 500 = 425 eligible, none employed yet.
    assert(sums[0].eligible_workers == 425 &&
           sums[0].unemployed == 425);
    assert(sums[1].eligible_workers == 0 &&
           sums[1].unemployed == 0);
    assert(sums[1].district == 1 && sums[1].residents == 0 &&
           sums[1].homes == 0);
    // Empty district (coverage vacuous) beats homeless one.
    assert(sums[1].utility_milli > sums[0].utility_milli);
    // Service tiers: queued capacity is not built capacity.
    assert(sums[0].service_tiers.food == 0 &&
           sums[0].service_tiers.leisure == 0 &&
           sums[0].service_tiers.worst() == 0);
    // Age structure: founding cohort is all working age.
    assert(sums[0].children == 0 && sums[0].working_age == 500 &&
           sums[0].retired == 0 && sums[0].dependency_per_mille == 0);
    assert(sums[1].dependency_per_mille == 0);  // empty district
    sim::DistrictTable broken;
    broken.district.push_back(-1);
    assert(sim::district_summaries(city.cohorts(), broken).empty());
  }

  // Service staffing (ADR 0006 slice 1): priority allocation,
  // effective coverage, staffed utility beats unstaffed.
  {
    sim::DistrictServices svc;
    svc.health_capacity = 5000;     // needs 100 staff
    svc.education_capacity = 2500;  // needs 100 staff
    svc.food_capacity = 2000;       // needs 10 staff
    auto none = sim::service_staffing_of(svc, 0);
    assert(none.health == 0 && none.education == 0 &&
           none.food == 0 && none.safety == 1000);  // no capacity
    auto half = sim::service_staffing_of(svc, 150);
    assert(half.health == 1000 && half.education == 500 &&
           half.food == 0 && half.worst() == 0);
    auto full = sim::service_staffing_of(svc, 100000);
    assert(full.worst() == 1000);
    assert(sim::service_staffing_of(svc, -5).health == 0);
    // Effective coverage: unstaffed half, staffed full.
    assert(sim::effective_coverage_milli(1000, 1000, 0) == 500);
    assert(sim::effective_coverage_milli(1000, 1000, 1000) == 1000);
    assert(sim::effective_coverage_milli(1000, 1000, 500) == 750);
    assert(sim::effective_coverage_milli(0, 1000, 1000) == 0);
    // A/B summary utility: same capacity, employed pool differs.
    auto summary_with_employed = [](int64_t employed) {
      sim::CohortTable t;
      t.resize(1);
      t.residents[0] = 1000;
      t.employed[0] = employed;
      sim::DistrictTable d;
      d.append_row(0);
      d.homes[0] = 1000;
      d.health_capacity[0] = 1000;
      d.education_capacity[0] = 1000;
      d.food_capacity[0] = 1000;
      return sim::district_summaries(t, d)[0];
    };
    auto unstaffed = summary_with_employed(0);
    auto staffed = summary_with_employed(1000);
    assert(staffed.utility_milli > unstaffed.utility_milli);
    assert(staffed.staffing.worst() == 1000);
    // Effective tiers: capacity tier full both ways, delivered
    // tier drops to basic when unstaffed.
    assert(unstaffed.service_tiers.health == 3 &&
           staffed.service_tiers.health == 3);
    assert(unstaffed.effective_tiers.health == 2 &&
           staffed.effective_tiers.health == 3);
    assert(sim::effective_service_tier(0, 1000, 1000) == 0);
    assert(sim::effective_service_tier(2000, 1000, 1000) == 4);
    assert(sim::effective_service_tier(2000, 1000, 0) == 2);
    std::printf("staffing utility unstaffed=%lld staffed=%lld\n",
                (long long)unstaffed.utility_milli,
                (long long)staffed.utility_milli);
  }

  // Needs-driven demography: health lowers mortality,
  // education lowers fertility, hostile inputs clamp.
  {
    auto neutral = sim::demographic_multipliers_for(500, 500);
    assert(neutral.birth_milli == 1000 &&
           neutral.death_milli == 1000);
    auto bare = sim::demographic_multipliers_for(0, 0);
    assert(bare.death_milli == 1300 && bare.birth_milli == 1100);
    auto served = sim::demographic_multipliers_for(1000, 1000);
    assert(served.death_milli == 700 &&
           served.birth_milli == 900);
    auto hostile = sim::demographic_multipliers_for(-999, 99999);
    assert(hostile.death_milli == 1300 &&
           hostile.birth_milli == 800);
    // A/B over 12 months at scale: full health dies less,
    // full education births less; accounting exact both ways.
    auto run_year = [](int64_t health, int64_t education) {
      sim::CohortTable t;
      t.resize(6);
      for (int b = 0; b < 6; ++b) {
        t.age_band[b] = b;
        t.residents[b] = 100000;
      }
      std::vector<sim::DistrictDemography> rates = {
          {0, sim::demographic_multipliers_for(health,
                                               education)}};
      int64_t births = 0, deaths = 0;
      for (int m = 1; m <= 12; ++m) {
        auto r = sim::cohort_monthly_step(
            &t, 42, static_cast<uint64_t>(m * 3600), 11, 8, -1,
            &rates);
        assert(r.applied && t.invariants_hold());
        births += r.births;
        deaths += r.deaths;
      }
      assert(t.total_residents() == 600000 + births - deaths);
      return std::pair<int64_t, int64_t>{births, deaths};
    };
    auto no_health = run_year(0, 500);
    auto full_health = run_year(1000, 500);
    assert(full_health.second < no_health.second);
    auto no_edu = run_year(500, 0);
    auto full_edu = run_year(500, 1000);
    assert(full_edu.first < no_edu.first);
    std::printf("demography needs deaths bare=%lld served=%lld "
                "births noedu=%lld fulledu=%lld\n",
                (long long)no_health.second,
                (long long)full_health.second,
                (long long)no_edu.first,
                (long long)full_edu.first);
    // Hostile multiplier in the list clamps, never zeroes.
    sim::CohortTable t;
    t.resize(1);
    t.residents[0] = 100000;
    std::vector<sim::DistrictDemography> evil = {
        {0, {-1000000, 1000000}}};
    auto r = sim::cohort_monthly_step(&t, 42, 3600, 11, 8, -1,
                                      &evil);
    assert(r.applied && r.births > 0 && r.deaths > 0);
  }

  // City budget core (ADR 0007 slice 1): exact tax/upkeep,
  // deficit, saturation, hostile clamps, fail closed.
  {
    sim::DistrictTable d;
    d.append_row(0);
    d.homes[0] = 1000;
    d.jobs[0] = 500;
    d.health_capacity[0] = 1000;     // 3/unit
    d.education_capacity[0] = 1000;  // 2/unit
    d.food_capacity[0] = 1000;
    // upkeep = 1000+500+3000+2000+1000 = 7500.
    const int64_t income_raw = int64_t{450000} << 32;
    auto m = sim::monthly_budget(10000, income_raw, d);
    // property tax = 1000 homes x 1.
    assert(m.applied && m.tax_revenue == 45000 &&
           m.property_tax == 1000 && m.upkeep == 7500 &&
           m.net == 38500 && m.balance_after == 48500 &&
           !m.deficit);
    // No income, empty treasury: deficit is reported.
    auto broke = sim::monthly_budget(0, 0, d);
    assert(broke.applied && broke.balance_after == -6500 &&
           broke.deficit);
    // Hostile policy/income clamp; tax capped at 100%.
    auto hostile = sim::monthly_budget(
        0, -5, d, sim::BudgetPolicy{99999});
    assert(hostile.tax_revenue == 0);
    auto full_tax = sim::monthly_budget(
        0, income_raw, d, sim::BudgetPolicy{99999});
    assert(full_tax.tax_revenue == 450000);
    // Saturation never overflows.
    sim::DistrictTable huge;
    huge.append_row(0);
    huge.health_capacity[0] = int64_t{4'000'000'000'000LL};
    auto sat = sim::monthly_budget(sim::kMaxBalance,
                                   INT64_MAX, huge);
    assert(sat.applied && sat.upkeep == sim::kMaxBalance &&
           sat.balance_after <= sim::kMaxBalance &&
           sat.balance_after >= -sim::kMaxBalance);
    // Slice 7x admin overhead: zero at/below 50000
    // residents (founding town untouched), 36 per
    // resident above; hostile population saturates.
    assert(sim::admin_overhead_for(0) == 0);
    assert(sim::admin_overhead_for(-100) == 0);
    assert(sim::admin_overhead_for(50000) == 0);
    assert(sim::admin_overhead_for(50001) ==
           sim::kAdminPerResident);
    assert(sim::admin_overhead_for(150000) ==
           100000 * sim::kAdminPerResident);
    assert(sim::admin_overhead_for(INT64_MAX) ==
           sim::kMaxBalance);
    auto admin = sim::monthly_budget(10000, income_raw, d,
                                     {}, nullptr, 0, 150000);
    assert(admin.admin_overhead ==
               100000 * sim::kAdminPerResident &&
           admin.net ==
               38500 - 100000 * sim::kAdminPerResident &&
           admin.balance_after ==
               48500 - 100000 * sim::kAdminPerResident &&
           admin.deficit);
    auto small = sim::monthly_budget(10000, income_raw, d,
                                     {}, nullptr, 0, 50000);
    assert(small.admin_overhead == 0 && small.net == 38500);
    // Broken table fails closed.
    sim::DistrictTable broken;
    broken.district.push_back(0);
    assert(!sim::monthly_budget(0, income_raw, broken).applied);
    // Slice 2 state wiring: monthly step taxes income into
    // the treasury; tax command changes policy (clamped);
    // higher tax -> higher treasury, same population path.
    auto run_city = [](int64_t tax_pm) {
      sim::Sim city(42);
      city.enqueue({1, sim::CommandType::kBuildHomes, 1000, 0});
      city.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
      city.enqueue({1, sim::CommandType::kAddJobs, 300, 0});
      city.enqueue({1, sim::CommandType::kSetIncomeTaxPerMille,
                    tax_pm, 0});
      for (int i = 0; i < 3600 * 3; ++i) city.tick();
      return city;
    };
    auto taxed = run_city(100);
    auto untaxed = run_city(0);
    assert(taxed.income_tax_per_mille() == 100);
    assert(untaxed.income_tax_per_mille() == 0);
    assert(taxed.last_budget().applied &&
           taxed.last_budget().tax_revenue > 0);
    assert(untaxed.last_budget().tax_revenue == 0);
    assert(taxed.treasury() > untaxed.treasury());
    assert(taxed.population() <= untaxed.population());  // tax burden
    assert(run_city(99999).income_tax_per_mille() == 1000);
    assert(run_city(-5).income_tax_per_mille() == 0);
    // Slice 7 property-tax policy: exact rate math, clamps,
    // command wiring, treasury/population tradeoff.
    {
      auto half = sim::monthly_budget(
          0, 0, d, sim::BudgetPolicy{100, 500});
      assert(half.property_tax == 500);  // 1000 homes x 0.5
      auto frac = sim::monthly_budget(
          0, 0, d, sim::BudgetPolicy{100, 333});
      assert(frac.property_tax == 333);
      auto hostile_p = sim::monthly_budget(
          0, 0, d, sim::BudgetPolicy{100, 999999});
      assert(hostile_p.property_tax == 50000);  // clamped 50/home (8e)
      auto neg_p = sim::monthly_budget(
          0, 0, d, sim::BudgetPolicy{100, -5});
      assert(neg_p.property_tax == 0);
      auto run_prop = [](int64_t rate) {
        sim::Sim city(42);
        city.enqueue({1, sim::CommandType::kBuildHomes, 1000, 0});
        city.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
        city.enqueue({1, sim::CommandType::kAddJobs, 300, 0});
        city.enqueue(
            {1, sim::CommandType::kSetPropertyTaxMilliPerHome,
             rate, 0});
        for (int i = 0; i < 3600 * 12; ++i) city.tick();
        return city;
      };
      auto levy = run_prop(10000);
      auto free = run_prop(0);
      assert(levy.property_tax_milli_per_home() == 10000);
      assert(free.property_tax_milli_per_home() == 0);
      // ADR 0012 slice 3: levy scales by land-value band
      // [0.5x, 1.5x] around the flat 10000 (exact band math
      // is pinned in the slice-3 pure test below).
      assert(levy.last_budget().property_tax >= 5000 &&
             levy.last_budget().property_tax <= 15000);
      assert(free.last_budget().property_tax == 0);
      assert(levy.treasury() > free.treasury());
      assert(levy.population() < free.population());  // burden
      assert(run_prop(999999).property_tax_milli_per_home() ==
             50000);  // slice 8e cap
      assert(run_prop(-5).property_tax_milli_per_home() == 0);
      std::printf("property tax treasury levy=%lld free=%lld "
                  "pop levy=%lld free=%lld\n",
                  (long long)levy.treasury(),
                  (long long)free.treasury(),
                  (long long)levy.population(),
                  (long long)free.population());
    }
    // Slice 8e levy probe (8d sketch): founding A/B at
    // 10/25/50 per home for 12 months under the raised
    // cap + saturating burden. Reject criterion from 8d:
    // founding pop must not collapse at rates a player
    // might pick; 50/home is the deliberate extreme.
    {
      auto run_levy = [](int64_t rate) {
        sim::Sim city(42);
        city.enqueue({1, sim::CommandType::kBuildHomes, 1000, 0});
        city.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
        city.enqueue({1, sim::CommandType::kAddJobs, 300, 0});
        city.enqueue(
            {1, sim::CommandType::kSetPropertyTaxMilliPerHome,
             rate, 0});
        for (int i = 0; i < 3600 * 12; ++i) city.tick();
        return city;
      };
      for (int64_t rate : {10000, 25000, 50000}) {
        auto c = run_levy(rate);
        std::printf("levy8e rate=%lld pop=%lld treasury=%lld "
                    "levy_month=%lld\n",
                    (long long)rate,
                    (long long)c.population(),
                    (long long)c.treasury(),
                    (long long)c.last_budget().property_tax);
        assert(c.property_tax_milli_per_home() == rate);
        // Exact (slice 8e): founding pop barely moves
        // 487 -> 484 from 10 to 50/home (migration
        // burden already saturates at 500 milli), while
        // treasury gains ~270k over 12 months -- the
        // raised cap is a real revenue lever that does
        // not collapse a founding town picked by
        // accident. Land-value factor 0.6x here.
        static const int64_t kPop[3] = {487, 484, 484};
        static const int64_t kTreasury[3] = {
            1040985, 1142237, 1310925};
        static const int64_t kLevy[3] = {5990, 15000, 30000};
        const int idx = rate == 10000 ? 0 : (rate == 25000 ? 1 : 2);
        assert(c.population() == kPop[idx]);
        assert(c.treasury() == kTreasury[idx]);
        assert(c.last_budget().property_tax == kLevy[idx]);
      }
      // Snapshot round-trip above the old cap: rate and
      // hash survive encode/decode (validation widened).
      auto rich = run_levy(25000);
      auto bytes = sim::encode_snapshot(
          sim::snapshot_of(rich, rich.seed()));
      sim::Snapshot back;
      assert(sim::decode_snapshot(bytes.data(), bytes.size(),
                                  &back));
      assert(back.property_tax_milli_per_home == 25000);
      assert(back.state_hash == rich.state_hash());
    }
    // Slice 8f megacity levy audit (pure): at the 7z
    // megacity scale (~560k weighted homes, levy 0.56M
    // at 1/home) the raised cap makes the levy a real
    // second leg beside 70.4M income tax: 14M/month at
    // 25/home, 28M at the 50/home cap (flat, exact).
    {
      sim::DistrictTable mega;
      mega.append_row(0);
      mega.homes[0] = 560000;
      auto at25 = sim::monthly_budget(
          0, 0, mega, sim::BudgetPolicy{100, 25000});
      assert(at25.property_tax == 14000000);
      auto at50 = sim::monthly_budget(
          0, 0, mega, sim::BudgetPolicy{100, 50000});
      assert(at50.property_tax == 28000000);
      std::printf("levy8f mega 25/home=%lld 50/home=%lld\n",
                  (long long)at25.property_tax,
                  (long long)at50.property_tax);
    }
    std::printf("budget state treasury taxed=%lld untaxed=%lld\n",
                (long long)taxed.treasury(),
                (long long)untaxed.treasury());
    // Service condition core (ADR 0006 slice 2, pure):
    // decay, factor, maintenance cost/spend exactness.
    assert(sim::condition_after_month(1000, 5) == 988);
    assert(sim::condition_after_month(3, 5) == 0);
    assert(sim::condition_after_month(1000, 7) == -1);
    assert(sim::condition_after_month(99999, 6) == 996);
    assert(sim::condition_factor_milli(0) == 500);
    assert(sim::condition_factor_milli(1000) == 1000);
    assert(sim::maintenance_cost(1000, 100) == 100);
    assert(sim::maintenance_cost(1, 1) == 1);  // ceil
    assert(sim::maintenance_cost(0, 100) == 0);
    auto maint = sim::apply_maintenance(800, 1000, 50);
    assert(maint.applied && maint.points_restored == 50 &&
           maint.spent == 50 && maint.condition_after == 850);
    auto full = sim::apply_maintenance(990, 1000, 100000);
    assert(full.condition_after == 1000 && full.spent == 10);
    auto none = sim::apply_maintenance(500, 0, 1000);
    assert(none.applied && none.spent == 0 &&
           none.condition_after == 500);
    assert(!sim::apply_maintenance(500, -1, 100).applied);
    assert(!sim::apply_maintenance(500, 100, -1).applied);
    // Maintenance grid property: never overspends, never
    // exceeds full condition, restores monotonically.
    for (int64_t cap : {1, 7, 999, 1000, 123456}) {
      int64_t prev = -1;
      for (int64_t budget = 0; budget <= 2000; budget += 37) {
        auto r = sim::apply_maintenance(250, cap, budget);
        assert(r.applied && r.spent <= budget);
        assert(r.condition_after >= 250 &&
               r.condition_after <= 1000);
        assert(r.condition_after >= prev);
        prev = r.condition_after;
      }
    }
    // A year unmaintained transport loses 144 points.
    int64_t cond = 1000;
    for (int i = 0; i < 12; ++i)
      cond = sim::condition_after_month(cond, 5);
    assert(cond == 856);
    // Condition state (ADR 0006 slice 2): built services decay
    // monthly, unbuilt stay 1000; maintenance spends treasury
    // capped at balance; ruined condition halves coverage.
    assert(sim::effective_coverage_milli(1000, 1000, 1000, 0) ==
           500);
    assert(sim::effective_coverage_milli(1000, 1000, 1000, 500) ==
           750);
    {
      sim::Sim worn(7);
      worn.enqueue({1, sim::CommandType::kBuildHomes, 1000, 0});
      worn.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
      worn.enqueue({1, sim::CommandType::kAddJobs, 300, 0});
      worn.enqueue(
          {1, sim::CommandType::kAddTransportCapacity, 1000, 0});
      // Transport takes 4 months: month 1 lands 250 (no decay
      // in completion month), month 2 decays then lands 250.
      for (int i = 0; i < 7200; ++i) worn.tick();
      assert(worn.services().transport_capacity == 500);
      const auto& dc = worn.districts().condition[0];
      assert(dc.v[5] == 988);   // transport decayed 12
      assert(dc.v[0] == 1000);  // food unbuilt: no decay
      const int64_t treasury_before = worn.treasury();
      assert(treasury_before > 0);
      worn.enqueue({7201, sim::CommandType::kMaintainTransport,
                    100000, 0});
      worn.tick();
      assert(worn.districts().condition[0].v[5] == 1000);
      assert(worn.treasury() == treasury_before - 6);
      // Maintenance never spends past the treasury or into a
      // district that does not exist.
      worn.enqueue({7202, sim::CommandType::kMaintainTransport,
                    100000, 9});
      worn.tick();
      assert(worn.treasury() == treasury_before - 6);
      auto sums = sim::district_summaries(worn.cohorts(),
                                          worn.districts());
      assert(sums.size() == 1 &&
             sums[0].condition.worst() == 1000);
      std::printf("condition transport=988->1000 spent=6\n");
    }
    // Tax burden: same city, 0% vs 50% income tax for a year;
    // the taxed city must end smaller (migration utility
    // -250 milli) while collecting more treasury.
    {
      auto run_tax = [](int64_t tax_pm) {
        sim::Sim city(11);
        city.enqueue({1, sim::CommandType::kBuildHomes, 2000, 0});
        city.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
        city.enqueue({1, sim::CommandType::kAddJobs, 600, 0});
        city.enqueue(
            {1, sim::CommandType::kAddFoodCapacity, 3000, 0});
        city.enqueue(
            {1, sim::CommandType::kAddHealthCapacity, 3000, 0});
        city.enqueue(
            {1, sim::CommandType::kAddEducationCapacity, 3000, 0});
        city.enqueue({1, sim::CommandType::kSetIncomeTaxPerMille,
                      tax_pm, 0});
        for (int i = 0; i < 3600 * 12; ++i) city.tick();
        return city;
      };
      auto free_city = run_tax(0);
      auto taxed_city = run_tax(500);
      assert(taxed_city.population() < free_city.population());
      assert(taxed_city.treasury() > free_city.treasury());
      std::printf("tax burden pop free=%lld taxed=%lld\n",
                  (long long)free_city.population(),
                  (long long)taxed_city.population());
    }
    // Construction costs (ADR 0007 slice 3): exact quotes,
    // partial build, demolition free/no refund, founding
    // grant, shortfall report visible.
    {
      auto q = sim::construction_quote(0, 100, 100000);
      assert(q.unit_cost == 20 && q.built == 100 &&
             q.spent == 2000 && q.fully_funded);
      q = sim::construction_quote(3, 1000, 5000);  // health
      assert(q.built == 83 && q.spent == 4980 &&
             !q.fully_funded);
      q = sim::construction_quote(0, 100, -50);
      assert(q.built == 0 && q.spent == 0);
      q = sim::construction_quote(12, 100, 100000);
      assert(q.built == 0 && q.unit_cost == 0);
      q = sim::construction_quote(0, INT64_MAX, 500000);
      assert(q.built == 25000 && q.spent == 500000);
      sim::Sim town(5);
      assert(town.treasury() == sim::kFoundingTreasury);
      town.enqueue({1, sim::CommandType::kBuildHomes, 1000, 0});
      town.enqueue(
          {1, sim::CommandType::kAddHealthCapacity, 1000, 0});
      town.tick();
      // Funded up front, queued (ADR 0008): nothing instant.
      assert(town.homes() == 0 && town.queued_units() == 2000);
      assert(town.treasury() ==
             sim::kFoundingTreasury - 20000 - 60000);
      assert(town.last_construction().spent == 60000 &&
             town.last_construction().queued == 1000 &&
             town.last_construction().built == 0);
      // Homes land in 2 months, health in 6: exact pacing.
      for (int i = 0; i < 3600 * 2 - 1; ++i) town.tick();
      assert(town.homes() == 1000);
      assert(town.services().health_capacity == 334);
      for (int i = 0; i < 3600 * 4; ++i) town.tick();
      assert(town.services().health_capacity == 1000);
      assert(town.queued_units() == 0);
      // Demolition: salvage refund 1/4 of unit cost (slice 6):
      // 400 homes * 20 / 4 = 2000 back, report carries it.
      const int64_t before = town.treasury();
      town.enqueue({town.tick_count() + 1,
                    sim::CommandType::kBuildHomes, -400, 0});
      town.tick();
      assert(town.homes() == 600 &&
             town.treasury() == before + 2000);
      assert(town.last_construction().refund == 2000 &&
             town.last_construction().built == -400);
      assert(sim::salvage_refund(3, 100) == 1500);
      assert(sim::salvage_refund(12, 100) == 0);
      assert(sim::salvage_refund(0, -5) == 0);
      // Over-demolition refunds only what existed.
      town.enqueue({town.tick_count() + 1,
                    sim::CommandType::kBuildHomes, -100000, 0});
      town.tick();
      assert(town.homes() == 0 &&
             town.last_construction().refund == 3000);
      // Unaffordable build: partial, treasury never negative
      // from construction, shortfall in report.
      sim::Sim poor(6);
      poor.enqueue({1, sim::CommandType::kBuildHomes,
                    INT64_MAX, 0});
      poor.tick();
      assert(poor.homes() == 0 && poor.treasury() == 0);
      assert(poor.last_construction().requested == INT64_MAX &&
             poor.last_construction().built == 0 &&
             poor.last_construction().queued == 25000);
      // Zero-affordable build creates no district row.
      poor.enqueue({2, sim::CommandType::kAddJobs, 10, 9});
      poor.tick();
      assert(poor.jobs() == 0 && poor.districts().size() == 1);
      std::printf("construction homes=1000 health=1000 "
                  "spent=80000 partial=25000\n");
    }
    // Deficit consequences (ADR 0007 slice 5): austerity
    // bands, effective coverage scaling, debt interest exact,
    // and a deficit city grows slower than a solvent twin.
    {
      assert(sim::deficit_austerity_milli(0) == 1000);
      assert(sim::deficit_austerity_milli(-1) == 750);
      assert(sim::deficit_austerity_milli(-100000) == 750);
      assert(sim::deficit_austerity_milli(-100001) == 500);
      assert(sim::deficit_austerity_milli(-500001) == 250);
      assert(sim::effective_coverage_milli(1000, 1000, 1000,
                                           1000, 500) == 500);
      assert(sim::effective_coverage_milli(1000, 1000, 1000) ==
             1000);
      sim::DistrictTable empty;
      auto owed = sim::monthly_budget(-200000, 0, empty);
      assert(owed.applied && owed.debt_interest == 1000 &&
             owed.net == -1000 &&
             owed.balance_after == -201000 && owed.deficit);
      auto solvent = sim::monthly_budget(200000, 0, empty);
      assert(solvent.debt_interest == 0 && solvent.net == 0);
      auto run_city = [](int64_t treasury) {
        sim::CohortTable cohorts;
        cohorts.resize(1);
        cohorts.residents[0] = 500;
        sim::DistrictTable districts;
        districts.append_row(0);
        districts.homes[0] = 1000;
        districts.jobs[0] = 300;
        districts.food_capacity[0] = 1000;
        districts.health_capacity[0] = 1000;
        districts.education_capacity[0] = 1000;
        districts.leisure_capacity[0] = 1000;
        districts.safety_capacity[0] = 1000;
        districts.transport_capacity[0] = 1000;
        districts.green_capacity[0] = 1000;
        sim::Sim city = sim::Sim::restore(42, 0, cohorts,
                                          districts, treasury,
                                          100);
        for (int i = 0; i < 3600 * 12; ++i) city.tick();
        return city;
      };
      auto rich = run_city(500000);
      auto broke_city = run_city(-600000);
      assert(broke_city.population() < rich.population());
      assert(broke_city.last_budget().debt_interest > 0);
      std::printf("deficit pop solvent=%lld broke=%lld "
                  "interest=%lld\n",
                  (long long)rich.population(),
                  (long long)broke_city.population(),
                  (long long)broke_city.last_budget()
                      .debt_interest);
    }
    std::printf("budget tax=%lld upkeep=%lld balance=%lld\n",
                (long long)m.tax_revenue, (long long)m.upkeep,
                (long long)m.balance_after);
  }

  // Age structure + dependency ratio from mixed bands.
  {
    sim::CohortTable t;
    t.resize(4);
    t.age_band = {0, 2, 4, 5};
    t.residents = {200, 500, 300, 100};
    sim::DistrictTable none;
    auto sums = sim::district_summaries(t, none);
    assert(sums.size() == 1);
    assert(sums[0].children == 200 && sums[0].working_age == 800 &&
           sums[0].retired == 100);
    assert(sums[0].children + sums[0].working_age +
               sums[0].retired ==
           sums[0].residents);
    assert(sums[0].dependency_per_mille == 375);  // 300*1000/800
    // Dependents with no working age saturate, never divide by 0.
    sim::CohortTable old;
    old.resize(1);
    old.age_band[0] = 5;
    old.residents[0] = 10;
    auto os = sim::district_summaries(old, none);
    assert(os[0].dependency_per_mille == 10000);
    std::printf("dependency mixed=%lld old-only=%lld\n",
                (long long)sums[0].dependency_per_mille,
                (long long)os[0].dependency_per_mille);
  }

  // Age-band participation helper (ADR 0005 slice 2 prep):
  // exact per-cohort floors, per-district filter, fail closed.
  {
    assert(sim::participation_per_mille_for_age_band(0) == 0);
    assert(sim::participation_per_mille_for_age_band(1) == 0);
    assert(sim::participation_per_mille_for_age_band(2) == 850);
    assert(sim::participation_per_mille_for_age_band(3) == 850);
    assert(sim::participation_per_mille_for_age_band(4) == 500);
    assert(sim::participation_per_mille_for_age_band(5) == 50);
    assert(sim::participation_per_mille_for_age_band(6) == 0);
    assert(sim::participation_per_mille_for_age_band(-1) == 0);
    sim::CohortTable t;
    t.resize(4);
    t.district = {0, 0, 0, 1};
    t.age_band = {0, 2, 5, 4};
    t.residents = {1000, 1000, 1000, 999};
    // d0: 0 + 850 + 50 = 900; d1: floor(999*500/1000) = 499.
    assert(sim::cohort_eligible_workers(t, 0) == 900);
    assert(sim::cohort_eligible_workers(t, 1) == 499);
    assert(sim::cohort_eligible_workers(t) == 1399);
    assert(sim::cohort_eligible_workers(t, 7) == 0);
    t.age_band[0] = 9;  // broken table
    assert(sim::cohort_eligible_workers(t) == -1);
  }

  // Commuting-aware employment: local hires first, surplus
  // jobs hire commuters, exact conservation, fail closed.
  {
    sim::CohortTable t;
    t.resize(3);
    t.district = {0, 1, 2};
    t.residents = {1000, 1000, 100};
    t.employed = {0, 0, 0};
    t.income = {0, 0, 0};
    sim::DistrictTable d;
    d.append_row(0); d.jobs[0] = 300;   // hires 300 of 850 local
    d.append_row(1); d.jobs[1] = 0;     // pure residential
    d.append_row(2); d.jobs[2] = 500;   // industrial: 85 local
    // eligible 850+850+85=1785, jobs 800: local 385, commuters
    // 415. ADR 0013 slice 2 distance-ordered: surplus district
    // 2 at (1,1) hires nearest first -- district 1 at (1,0),
    // distance 1, before district 0 at (0,0), distance 2 -- so
    // all 415 commuters come from district 1.
    auto r = sim::assign_employment_districts(&t, d);
    assert(r.applied && r.assigned == 800);
    assert(r.local_assigned == 385 && r.commuters == 415);
    assert(t.employed[0] == 300 && t.employed[1] == 415 &&
           t.employed[2] == 85);
    assert(t.invariants_hold());
    // Jobs beyond eligible cap at eligible; no commuters left.
    d.jobs[2] = INT64_MAX / 2;
    auto r2 = sim::assign_employment_districts(&t, d);
    assert(r2.applied && r2.assigned == 1785 &&
           r2.local_assigned == 385 && r2.commuters == 1400);
    // All-children cohorts: nobody eligible, employed falls to 0.
    t.age_band = {0, 1, 0};
    auto r3 = sim::assign_employment_districts(&t, d);
    assert(r3.applied && r3.assigned == 0 && t.employed[0] == 0);
    // Append order does not change the result.
    sim::CohortTable t2;
    t2.resize(3);
    t2.district = {2, 0, 1};
    t2.residents = {100, 1000, 1000};
    t2.employed = {0, 0, 0};
    t2.income = {0, 0, 0};
    sim::DistrictTable d2;
    d2.append_row(2); d2.jobs[0] = 500;
    d2.append_row(1);
    d2.append_row(0); d2.jobs[2] = 300;
    auto r4 = sim::assign_employment_districts(&t2, d2);
    // Positions follow append order (spiral), so district 2
    // sits at (0,0) here and district 1 at (1,0) is still the
    // nearest home district: same totals, commuters from 1.
    assert(r4.applied && r4.assigned == 800 &&
           t2.employed[0] == 85 && t2.employed[1] == 300 &&
           t2.employed[2] == 415);
    // Broken tables fail closed untouched.
    t.employed[0] = t.residents[0] + 1;
    uint64_t bh = t.state_hash();
    assert(!sim::assign_employment_districts(&t, d).applied);
    assert(t.state_hash() == bh);
    sim::DistrictTable bad;
    bad.district.push_back(0);  // inconsistent column lengths
    sim::CohortTable ok;
    ok.resize(1);
    ok.district = {0}; ok.residents = {10};
    ok.employed = {0}; ok.income = {0};
    assert(!sim::assign_employment_districts(&ok, bad)
                .applied);
    assert(ok.employed[0] == 0);
    // Property: 200 deterministic pseudo-random district sets
    // conserve exactly: assigned == min(jobs, eligible) ==
    // local + commuters, invariants hold, employed per
    // district never exceeds its eligible cap.
    uint64_t rng = 0x123456789abcdef0ull;
    auto next = [&] {
      rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
      return rng;
    };
    for (int iter = 0; iter < 200; ++iter) {
      const int nd = 1 + static_cast<int>(next() % 6);
      sim::CohortTable pt;
      sim::DistrictTable pd;
      int64_t jobs_total = 0, eligible_total = 0;
      for (int d = 0; d < nd; ++d) {
        const int64_t res = static_cast<int64_t>(next() % 5000);
        pt.append_row(d);
        pt.residents[d] = res;
        pd.append_row(d);
        pd.jobs[d] = static_cast<int64_t>(next() % 4000);
        jobs_total += pd.jobs[d];
        eligible_total += res * 850 / 1000;  // founding band 2
      }
      auto pr = sim::assign_employment_districts(&pt, pd);
      const int64_t expect =
          jobs_total < eligible_total ? jobs_total : eligible_total;
      assert(pr.applied && pr.assigned == expect);
      assert(pr.local_assigned + pr.commuters == expect);
      assert(pt.invariants_hold());
      for (int d = 0; d < nd; ++d)
        assert(pt.employed[d] <= pt.residents[d] * 850 / 1000);
    }
    // ADR 0013 slice 2 A/B: equal remaining workers near and
    // far, one industrial district: nearer hires strictly
    // more, total assigned unchanged at min(jobs, eligible).
    {
      sim::CohortTable ct;
      ct.resize(3);
      ct.district = {0, 1, 2};
      ct.residents = {0, 1000, 1000};
      ct.employed = {0, 0, 0};
      ct.income = {0, 0, 0};
      sim::DistrictTable cd;
      cd.append_row(0); cd.jobs[0] = 1000;  // industrial (0,0)
      cd.append_row(1);                    // near (1,0)
      cd.append_row(2);                    // far, moved below
      cd.grid_x[2] = 5; cd.grid_y[2] = 0;
      auto cr = sim::assign_employment_districts(&ct, cd);
      assert(cr.applied && cr.assigned == 1000 &&
             cr.local_assigned == 0 && cr.commuters == 1000);
      assert(ct.employed[1] == 850 && ct.employed[2] == 150);
      assert(ct.employed[1] > ct.employed[2]);
      // Employment access discounts jobs by distance band:
      // 1000 jobs at distance 1 (x500) + 1000 at distance 2
      // (x333) over 1000 eligible reads 833.
      sim::DistrictTable ad;
      ad.append_row(0);
      ad.append_row(1); ad.jobs[1] = 1000;
      ad.append_row(2); ad.jobs[2] = 1000;
      assert(sim::commute_discount_milli(0) == 1000);
      assert(sim::commute_discount_milli(1) == 500);
      assert(sim::commute_discount_milli(2) == 333);
      assert(sim::commute_discount_milli(-3) == 1000);
      assert(sim::employment_access_district_milli(
                 ad, sim::GridCell{0, 0}, 1000) == 833);
      assert(sim::employment_access_district_milli(
                 ad, sim::GridCell{0, 0}, 0) == 1000);
      sim::DistrictTable empty;
      assert(sim::employment_access_district_milli(
                 empty, sim::GridCell{0, 0}, 0) == 500);
      assert(sim::employment_access_district_milli(
                 empty, sim::GridCell{0, 0}, 100) == 0);
      std::printf("distance commute near=%lld far=%lld "
                  "access=%lld\n",
                  (long long)ct.employed[1],
                  (long long)ct.employed[2],
                  (long long)sim::employment_access_district_milli(
                      ad, sim::GridCell{0, 0}, 1000));
    }
    std::printf("commuting employment local=%lld commuters=%lld\n",
                (long long)r.local_assigned,
                (long long)r.commuters);
  }

  // Construction queue (ADR 0008 slice 1): exact pacing,
  // insertion order, hostile input fails closed.
  {
    sim::ConstructionQueue q;
    const uint64_t rej1 = q.enqueue(-1, 0, 10);
    const uint64_t rej2 = q.enqueue(0, 12, 10);
    const uint64_t rej3 = q.enqueue(0, 0, 0);
    const uint64_t rej4 =
        q.enqueue(0, 0, sim::kMaxQueuedUnits + 1);
    assert(rej1 == 0 && rej2 == 0 && rej3 == 0 && rej4 == 0);
    assert(q.rows.empty());
    const uint64_t homes = q.enqueue(0, 0, 101);   // 2 months
    const uint64_t health = q.enqueue(1, 3, 60);   // 6 months
    assert(homes != 0 && health > homes);
    assert(q.queued_units() == 161);
    auto m1 = q.advance_month();
    assert(m1.applied && m1.completions.size() == 2);
    assert(m1.completions[0].id == homes &&
           m1.completions[0].units == 50 &&
           !m1.completions[0].finished);
    assert(m1.completions[1].id == health &&
           m1.completions[1].units == 10);
    assert(q.progress_milli(homes) == 500);
    auto m2 = q.advance_month();
    assert(m2.completions[0].units == 51 &&
           m2.completions[0].finished);
    assert(q.rows.size() == 1 && q.queued_units() == 40);
    assert(q.progress_milli(homes) == -1);
    int64_t health_done = 20;
    for (int i = 0; i < 4; ++i) {
      auto m = q.advance_month();
      assert(m.applied && m.completions.size() == 1);
      health_done += m.completions[0].units;
    }
    assert(health_done == 60 && q.rows.empty());
    // Tiny build still takes its full months, never instant.
    sim::ConstructionQueue tiny;
    const uint64_t tiny_id = tiny.enqueue(2, 3, 1);
    assert(tiny_id != 0);
    for (int i = 0; i < 5; ++i) {
      auto m = tiny.advance_month();
      assert(m.completions[0].units == 0 &&
             !m.completions[0].finished);
    }
    auto last = tiny.advance_month();
    assert(last.completions[0].units == 1 &&
           last.completions[0].finished && tiny.rows.empty());
    // Broken row: advance mutates nothing.
    sim::ConstructionQueue bad;
    const uint64_t bad_id = bad.enqueue(0, 0, 10);
    assert(bad_id != 0);
    bad.rows[0].units_done = 10;  // done >= total: hostile
    auto bm = bad.advance_month();
    assert(!bm.applied && bm.completions.empty());
    assert(bad.rows.size() == 1 && bad.rows[0].units_done == 10);

    // Property: random queues conserve units exactly and
    // every row finishes within its build_months.
    uint64_t rng = 12345;
    auto next = [&] {
      rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
      return rng >> 33;
    };
    for (int iter = 0; iter < 100; ++iter) {
      sim::ConstructionQueue pq;
      int64_t total = 0;
      const int rows = 1 + static_cast<int>(next() % 8);
      for (int i = 0; i < rows; ++i) {
        const int64_t units = 1 + static_cast<int64_t>(next() % 5000);
        const uint64_t pid = pq.enqueue(
            static_cast<int64_t>(next() % 4),
            static_cast<int>(next() % 9), units);
        assert(pid != 0);
        total += units;
      }
      int64_t completed = 0;
      for (int month = 0; month < 6 && !pq.rows.empty();
           ++month) {
        auto m = pq.advance_month();
        assert(m.applied);
        completed += m.units_completed;
        assert(completed + pq.queued_units() == total);
        assert(pq.invariants_hold());
      }
      assert(pq.rows.empty() && completed == total);
    }
    // Cancel (ADR 0008 slice 3): refund 3/4 of unbuilt cost,
    // completed units stay, unknown id is a no-op.
    assert(sim::cancellation_refund(0, 100) == 1500);
    assert(sim::cancellation_refund(3, 101) == 4545);
    assert(sim::cancellation_refund(12, 100) == 0);
    sim::Sim cancel_city(3);
    cancel_city.enqueue(
        {1, sim::CommandType::kAddHealthCapacity, 600, 0});
    cancel_city.tick();
    const int64_t spent_treasury = cancel_city.treasury();
    assert(spent_treasury == sim::kFoundingTreasury - 36000);
    for (int i = 0; i < 3600; ++i) cancel_city.tick();
    // Month 1 landed floor(600*167/1000)=100, 500 unbuilt.
    assert(cancel_city.services().health_capacity == 100);
    const int64_t before_cancel = cancel_city.treasury();
    cancel_city.enqueue(
        {3602, sim::CommandType::kCancelConstruction, 1, 0});
    cancel_city.tick();
    // Refund 500*60*3/4 = 22500; built 100 stays, queue empty.
    assert(cancel_city.treasury() == before_cancel + 22500);
    assert(cancel_city.services().health_capacity == 100);
    assert(cancel_city.queued_units() == 0);
    assert(cancel_city.last_construction().refund == 22500 &&
           cancel_city.last_construction().built == 100 &&
           cancel_city.last_construction().queued == -500);
    cancel_city.enqueue(
        {3603, sim::CommandType::kCancelConstruction, 99, 0});
    cancel_city.tick();
    assert(cancel_city.treasury() == before_cancel + 22500);
    // Fuzz: random builds/demolitions/cancels across
    // districts; invariants + snapshot v11 round-trip hold
    // every month (queue state survives save/load).
    {
      uint64_t frng = 999;
      auto fnext = [&] {
        frng = frng * 6364136223846793005ULL +
               1442695040888963407ULL;
        return frng >> 33;
      };
      for (int trial = 0; trial < 10; ++trial) {
        sim::Sim fz(1000 + trial);
        fz.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
        for (int month = 0; month < 12; ++month) {
          for (int k = 0; k < 4; ++k) {
            if (fnext() % 5 == 4) {
              fz.enqueue({fz.tick_count() + 1,
                          sim::CommandType::kCancelConstruction,
                          static_cast<int64_t>(1 + fnext() % 40),
                          0});
            } else {
              auto type = static_cast<sim::CommandType>(
                  2 + fnext() % 9);
              fz.enqueue({fz.tick_count() + 1, type,
                          static_cast<int64_t>(fnext() % 2000) -
                              200,
                          static_cast<int32_t>(fnext() % 3)});
            }
          }
          for (int i = 0; i < 3600; ++i) fz.tick();
          assert(fz.cohorts().invariants_hold() &&
                 fz.districts().invariants_hold() &&
                 fz.construction_queue().invariants_hold());
          auto fbytes = sim::encode_snapshot(
              sim::snapshot_of(fz, fz.seed()));
          assert(!fbytes.empty());
          sim::Snapshot fback;
          assert(sim::decode_snapshot(fbytes.data(),
                                      fbytes.size(), &fback));
          assert(fback.state_hash == fz.state_hash());
        }
      }
    }
    std::printf("construction queue pacing ok\n");
  }

  {
    // ADR 0009 slice 1: zoning pure core. A/B demand:
    // high-utility district develops strictly faster than
    // low-utility at equal zoning; exact accounting, never
    // above ceiling, queued counts against the gap, built
    // above ceiling never shrinks, hostile fails closed.
    auto run_zone = [](int64_t utility) {
      std::array<int64_t, 3> ceil{10000, 5000, 2000};
      std::array<int64_t, 3> built{0, 0, 0};
      std::array<int64_t, 3> queued{0, 0, 0};
      int64_t total_dev = 0;
      for (int m = 0; m < 12; ++m) {
        auto z = sim::zoning_develop_month(ceil, built,
                                           queued, utility);
        assert(z.applied);
        for (int u = 0; u < 3; ++u) {
          assert(z.developed[u] >= 0);
          built[u] += z.developed[u];
          total_dev += z.developed[u];
          assert(built[u] <= ceil[u]);
          assert(z.gap_after[u] == ceil[u] - built[u]);
        }
      }
      assert(total_dev == built[0] + built[1] + built[2]);
      return built;
    };
    auto hi = run_zone(900);
    auto lo = run_zone(100);
    assert(hi[0] > lo[0] && hi[1] > lo[1] && hi[2] > lo[2]);
    auto none = run_zone(0);
    assert(none[0] == 0 && none[1] == 0 && none[2] == 0);
    // Queued units already claim part of the gap.
    auto zq = sim::zoning_develop_month(
        {1000, 0, 0}, {0, 0, 0}, {1000, 0, 0}, 1000);
    assert(zq.applied && zq.developed[0] == 0 &&
           zq.gap_after[0] == 0);
    // Built above ceiling: no shrink, no development.
    auto zo = sim::zoning_develop_month(
        {100, 0, 0}, {500, 0, 0}, {0, 0, 0}, 1000);
    assert(zo.applied && zo.developed[0] == 0 &&
           zo.gap_after[0] == 0);
    // Small gap cannot stall on rounding.
    auto zs = sim::zoning_develop_month(
        {1, 0, 0}, {0, 0, 0}, {0, 0, 0}, 1);
    assert(zs.applied && zs.developed[0] == 1 &&
           zs.gap_after[0] == 0);
    // Hostile input fails closed.
    for (auto bad : {sim::zoning_develop_month(
                         {-1, 0, 0}, {0, 0, 0}, {0, 0, 0}, 500),
                     sim::zoning_develop_month(
                         {100, 0, 0}, {0, 0, 0}, {0, 0, 0}, 1001),
                     sim::zoning_develop_month(
                         {100, 0, 0}, {0, -5, 0}, {0, 0, 0}, 500),
                     sim::zoning_develop_month(
                         {INT64_MAX, 0, 0}, {0, 0, 0},
                         {0, 0, 0}, 500)}) {
      assert(!bad.applied && bad.developed[0] == 0);
    }
    // Property: 200 deterministic random zonings, 24
    // months each; built+queued never exceeds ceiling when
    // it starts below it, developed sums exact.
    {
      uint64_t zs = 0x9e3779b97f4a7c15ULL;
      auto znext = [&]() {
        zs ^= zs << 13; zs ^= zs >> 7; zs ^= zs << 17;
        return zs;
      };
      for (int trial = 0; trial < 200; ++trial) {
        std::array<int64_t, 3> ceil, built, queued;
        for (int u = 0; u < 3; ++u) {
          ceil[u] = static_cast<int64_t>(znext() % 20000);
          built[u] = ceil[u] == 0
              ? 0
              : static_cast<int64_t>(znext() %
                                     (uint64_t)ceil[u]);
          queued[u] = 0;
        }
        int64_t utility =
            static_cast<int64_t>(znext() % 1001);
        int64_t dev_sum = 0, start_sum = 0;
        for (int u = 0; u < 3; ++u) start_sum += built[u];
        for (int m = 0; m < 24; ++m) {
          auto z = sim::zoning_develop_month(ceil, built,
                                             queued, utility);
          assert(z.applied);
          for (int u = 0; u < 3; ++u) {
            built[u] += z.developed[u];
            dev_sum += z.developed[u];
            assert(built[u] <= ceil[u]);
            assert(z.gap_after[u] == ceil[u] - built[u]);
          }
        }
        int64_t end_sum = built[0] + built[1] + built[2];
        assert(end_sum - start_sum == dev_sum);
      }
    }
    // Zone quote: cheaper than building, partial exact.
    auto zquote = sim::zone_quote(sim::kZoneResidential,
                                  1000, 100000);
    assert(zquote.zoned == 1000 && zquote.spent == 1000 &&
           zquote.fully_funded);
    zquote = sim::zone_quote(sim::kZoneCivic, 1000, 500);
    assert(zquote.zoned == 250 && zquote.spent == 500 &&
           !zquote.fully_funded);
    zquote = sim::zone_quote(9, 1000, 100000);
    assert(zquote.zoned == 0 && zquote.spent == 0);
    zquote = sim::zone_quote(sim::kZoneCommercial,
                             INT64_MAX, 100000);
    assert(zquote.zoned == 0 && zquote.spent == 0);
    std::printf("zoning hi=%lld/%lld/%lld lo=%lld/%lld/%lld\n",
                (long long)hi[0], (long long)hi[1],
                (long long)hi[2], (long long)lo[0],
                (long long)lo[1], (long long)lo[2]);
  }
  {
    // ADR 0009 slice 2: zone commands cost treasury, partial
    // when unaffordable; monthly development enqueues
    // construction (never instant, never above ceiling);
    // lowering a ceiling is free and evicts nothing.
    sim::Sim z(7);
    z.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
    z.enqueue({1, sim::CommandType::kZoneResidential, 10000, 0});
    z.enqueue({1, sim::CommandType::kZoneCommercial, 5000, 0});
    z.enqueue({1, sim::CommandType::kZoneCivic, 7000, 0});
    const int64_t treasury0 = z.treasury();
    for (int i = 0; i < 3600; ++i) z.tick();  // month 1
    // Zoning fees: 10000*1 + 5000*1 + 7000*2 = 29000.
    assert(z.zoning().ceilings_of(0)[0] == 10000);
    assert(z.zoning().ceilings_of(0)[2] == 7000);
    assert(z.queued_units() > 0);       // development queued
    assert(z.homes() == 0);             // not instant
    const int64_t queued1 = z.queued_units();
    for (int i = 0; i < 3600 * 11; ++i) z.tick();
    // After a year homes landed but never above ceiling,
    // built+queued still bounded by ceiling per use.
    assert(z.homes() > 0 && z.homes() <= 10000);
    int64_t qh = 0, qj = 0;
    for (const auto& r : z.construction_queue().rows) {
      if (r.kind == 0) qh += r.units_total - r.units_done;
      if (r.kind == 1) qj += r.units_total - r.units_done;
    }
    assert(z.homes() + qh <= 10000);
    assert(z.jobs() + qj <= 5000);
    assert(z.services().food_capacity > 0);  // civic split
    std::printf("zoning slice2 queued1=%lld homes12=%lld "
                "jobs12=%lld treasury_delta=%lld\n",
                (long long)queued1, (long long)z.homes(),
                (long long)z.jobs(),
                (long long)(z.treasury() - treasury0));
    // Partial zoning when unaffordable + free dezone.
    sim::Sim poor = sim::Sim::restore(
        7, 0, sim::CohortTable{}, sim::DistrictTable{},
        /*treasury=*/300, 100, 1000);
    poor.enqueue({1, sim::CommandType::kZoneCivic, 1000, 1});
    poor.tick();
    assert(poor.zoning().ceilings_of(1)[2] == 150);  // 300/2
    assert(poor.treasury() == 0);
    assert(poor.last_construction().built == 150 &&
           poor.last_construction().spent == 300);
    poor.enqueue({2, sim::CommandType::kZoneCivic, 10, 1});
    poor.tick();
    assert(poor.zoning().ceilings_of(1)[2] == 10);
    assert(poor.treasury() == 0);  // lowering free
    // Hostile: negative district / huge target clamped.
    sim::Sim hostile(7);
    hostile.enqueue({1, sim::CommandType::kZoneResidential,
                     INT64_MAX, -1});
    hostile.tick();
    assert(hostile.zoning().rows.empty());
  }

  {
    // ADR 0009 slice 3: dezone abandonment pure core.
    // Excess 600/300/630 at 50 permille -> 30/15/31 gone,
    // never below ceiling, at least 1 while excess remains.
    auto ab = sim::zoning_abandon_month({400, 200, 70},
                                        {1000, 500, 700});
    assert(ab.applied);
    assert(ab.abandoned[0] == 30 && ab.abandoned[1] == 15 &&
           ab.abandoned[2] == 31);
    assert(ab.excess_after[0] == 570 &&
           ab.excess_after[2] == 599);
    auto ab1 = sim::zoning_abandon_month({999, 0, 0},
                                         {1000, 0, 0});
    assert(ab1.abandoned[0] == 1 &&
           ab1.excess_after[0] == 0);  // min 1, lands on cap
    auto ab0 = sim::zoning_abandon_month({1000, 500, 700},
                                         {1000, 500, 700});
    assert(ab0.applied && ab0.abandoned[0] == 0 &&
           ab0.abandoned[1] == 0 && ab0.abandoned[2] == 0);
    auto ab_bad = sim::zoning_abandon_month({-1, 0, 0},
                                            {100, 0, 0});
    assert(!ab_bad.applied);
    // Property: 200 random tables, 60 months each: exact
    // accounting, monotone toward ceiling, never below it,
    // reaches ceiling exactly (min-1 rule cannot stall).
    uint64_t rng = 0xA57A1E5ULL;
    auto rnd = [&rng](int64_t n) {
      rng = rng * 6364136223846793005ULL +
            1442695040888963407ULL;
      return static_cast<int64_t>((rng >> 33) %
                                  static_cast<uint64_t>(n));
    };
    for (int trial = 0; trial < 200; ++trial) {
      std::array<int64_t, 3> ceil{}, built{};
      for (int u = 0; u < 3; ++u) {
        ceil[u] = rnd(5000);
        built[u] = ceil[u] + rnd(5000);
      }
      for (int m = 0; m < 60; ++m) {
        auto step = sim::zoning_abandon_month(ceil, built);
        assert(step.applied);
        for (int u = 0; u < 3; ++u) {
          assert(step.abandoned[u] >= 0 &&
                 step.abandoned[u] <= built[u] - ceil[u]);
          assert(step.excess_after[u] ==
                 built[u] - ceil[u] - step.abandoned[u]);
          built[u] -= step.abandoned[u];
          assert(built[u] >= ceil[u]);
        }
      }
      for (int u = 0; u < 3; ++u) {
        // 50 permille/month for 60 months removes >95% of
        // any excess up to 5000; remainder is small.
        assert(built[u] - ceil[u] <= 250);
      }
    }
    // Sim wiring: zoned district sheds excess gradually
    // with salvage; unzoned district untouched.
    sim::DistrictTable dt;
    dt.append_row(0);
    dt.homes[0] = 1000;
    dt.jobs[0] = 500;
    dt.food_capacity[0] = 700;
    dt.append_row(1);
    dt.homes[1] = 1000;  // no zoning row: never abandoned
    sim::ZoningTable zt;
    zt.rows.push_back({0, {400, 200, 70}});
    sim::Sim dz = sim::Sim::restore(
        7, 0, sim::CohortTable{}, dt, /*treasury=*/0, 100,
        1000, sim::ConstructionQueue{}, zt);
    for (int i = 0; i < 3600; ++i) dz.tick();  // month 1
    assert(dz.districts().homes[0] == 970);   // -30, gradual
    assert(dz.districts().jobs[0] == 485);    // -15
    assert(dz.districts().food_capacity[0] == 669);  // -31
    assert(dz.districts().homes[1] == 1000);  // unzoned safe
    assert(dz.last_abandonment().units == 76);
    // Salvage: 30*20/4 + 15*30/4 + 31*15/4
    // = 150+112+116 = 378,
    // minus month upkeep/property tax in treasury; refund
    // itself is reported exact.
    assert(dz.last_abandonment().refund == 378);
    for (int i = 0; i < 3600 * 11; ++i) dz.tick();
    assert(dz.districts().homes[0] > 400 &&
           dz.districts().homes[0] < 970);
    assert(dz.districts().homes[1] == 1000);
    std::printf("zoning slice3 homes12=%lld jobs12=%lld "
                "food12=%lld\n",
                (long long)dz.districts().homes[0],
                (long long)dz.districts().jobs[0],
                (long long)dz.districts().food_capacity[0]);
  }

  {
    // ADR 0010 slice 1: utilities gate pure core.
    auto full = sim::utility_gate(800, 200, 1000, 1500);
    assert(full.applied && full.demand_units == 1000);
    assert(full.power_milli == 1000 &&
           full.water_milli == 1000 &&
           full.factor_milli == 1000);
    auto half = sim::utility_gate(800, 200, 500, 1000);
    assert(half.power_milli == 500 &&
           half.factor_milli == 500);  // worse of the two
    auto none = sim::utility_gate(800, 200, 0, 0);
    assert(none.power_milli == 0 &&
           none.factor_milli == 100);  // floor, no soft-lock
    auto empty = sim::utility_gate(0, 0, 0, 0);
    assert(empty.applied && empty.factor_milli == 1000);
    auto bad = sim::utility_gate(-1, 0, 0, 0);
    assert(!bad.applied && bad.factor_milli == 0);
    // A/B: development at equal zoning/demand is strictly
    // faster powered than unpowered (factor scales demand).
    auto dev = [](int64_t factor) {
      return sim::zoning_develop_month(
                 {10000, 0, 0}, {1000, 0, 0}, {0, 0, 0},
                 900 * factor / 1000)
          .developed[0];
    };
    assert(dev(1000) > dev(500) && dev(500) > dev(100));
    std::printf("utilities gate full=%lld half=%lld "
                "none=%lld dev=%lld/%lld/%lld\n",
                (long long)full.factor_milli,
                (long long)half.factor_milli,
                (long long)none.factor_milli,
                (long long)dev(1000), (long long)dev(500),
                (long long)dev(100));
  }
  {
    // ADR 0010 slice 2: state + commands + development gate.
    auto zoned_city = [](int64_t power, int64_t water) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.power_capacity[0] = power;
      dt.water_capacity[0] = water;
      sim::ZoningTable zt;
      zt.rows.push_back({0, {10000, 0, 0}});
      return sim::Sim::restore(7, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               zt);
    };
    sim::Sim powered = zoned_city(1000, 1000);
    sim::Sim unpowered = zoned_city(0, 0);
    for (int i = 0; i < 3600; ++i) {
      powered.tick();
      unpowered.tick();
    }
    assert(powered.queued_units() > unpowered.queued_units());
    assert(unpowered.queued_units() > 0);  // floor, no stall
    auto sums = sim::district_summaries(
        powered.cohorts(), powered.districts());
    assert(sums.size() == 1 &&
           sums[0].utility_factor_milli == 1000 &&
           sums[0].power_capacity == 1000);
    // Build command queues kind 9 at cost 40/unit [GT],
    // lands after 4 build months; demolition salvages 1/4.
    sim::Sim build(3);
    build.enqueue({1, sim::CommandType::kAddPowerCapacity,
                   100});
    build.enqueue({1, sim::CommandType::kAddWaterCapacity,
                   50});
    build.tick();
    assert(build.queued_units() == 150);
    assert(build.treasury() == 500000 - 4000 - 1500);
    assert(build.power_capacity() == 0);  // not instant
    for (int i = 0; i < 3600 * 4; ++i) build.tick();
    assert(build.power_capacity() == 100 &&
           build.water_capacity() == 50);
    const int64_t before = build.treasury();
    build.enqueue({build.tick_count() + 1,
                   sim::CommandType::kAddPowerCapacity, -40});
    build.tick();
    assert(build.power_capacity() == 60);
    assert(build.treasury() == before + 400);  // 40*40/4
    std::printf("utilities slice2 powered_q=%lld "
                "unpowered_q=%lld power=%lld water=%lld\n",
                (long long)powered.queued_units(),
                (long long)unpowered.queued_units(),
                (long long)build.power_capacity(),
                (long long)build.water_capacity());
  }
  {
    // ADR 0010 slice 3: utilities feed the housing need.
    auto full = sim::utility_gate(800, 200, 1000, 1000);
    auto half = sim::utility_gate(800, 200, 500, 1000);
    auto none = sim::utility_gate(800, 200, 0, 1000);
    assert(sim::housing_need_with_utilities(800, full) == 800);
    assert(sim::housing_need_with_utilities(800, half) == 500);
    assert(sim::housing_need_with_utilities(800, none) == 200);
    assert(sim::housing_need_with_utilities(
               800, sim::utility_gate(-1, 0, 0, 0)) == 0);
    assert(sim::housing_need_with_utilities(1001, full) == 0);
    assert(sim::housing_need_with_utilities(-5, full) == 0);
    // A/B migration: identical serviced cities, one without
    // power/water, 12 months. No zoning, so development
    // cannot confound; only the housing need differs.
    auto city = [](int64_t power, int64_t water) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.jobs[0] = 300;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = 3000;
      dt.green_capacity[0] = 3000;
      dt.power_capacity[0] = power;
      dt.water_capacity[0] = water;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim serviced = city(1300, 1300);
    sim::Sim unserviced = city(0, 0);
    auto s0 = sim::district_summaries(serviced.cohorts(),
                                      serviced.districts());
    auto u0 = sim::district_summaries(unserviced.cohorts(),
                                      unserviced.districts());
    assert(s0.size() == 1 && u0.size() == 1);
    assert(s0[0].utility_milli > u0[0].utility_milli);
    for (int i = 0; i < 3600 * 12; ++i) {
      serviced.tick();
      unserviced.tick();
    }
    assert(serviced.population() > unserviced.population());
    std::printf("utilities slice3 util=%lld/%lld pop12=%lld/%lld\n",
                (long long)s0[0].utility_milli,
                (long long)u0[0].utility_milli,
                (long long)serviced.population(),
                (long long)unserviced.population());
  }
  {
    // ADR 0011 slice 1: pollution pure core.
    auto founding = sim::pollution_reading(1000, 300, 3000, 618);
    assert(founding.applied &&
           founding.industrial_share_milli == 230 &&
           founding.green_coverage_milli == 1000 &&
           founding.pollution_milli == 115 &&
           founding.environment_milli == 943);
    auto industrial = sim::pollution_reading(1000, 3000, 0, 1000);
    assert(industrial.pollution_milli == 750 &&
           industrial.environment_milli == 0);
    auto clean = sim::pollution_reading(1000, 0, 1000, 1000);
    assert(clean.pollution_milli == 0 &&
           clean.environment_milli == 1000);
    auto half_green = sim::pollution_reading(1000, 1000, 500, 1000);
    auto full_green = sim::pollution_reading(1000, 1000, 1000, 1000);
    assert(half_green.pollution_milli == 375 &&
           half_green.environment_milli == 313);
    assert(full_green.pollution_milli == 250 &&
           full_green.environment_milli == 875);
    // Slice 8c: park-heavy green (>5x residents) absorbs
    // further (bonus to 250 at 8x), lifting the jobs==homes
    // environment ceiling 875 -> 938; routine surplus at
    // 3x stays on the old curve, 6.5x sits halfway (bonus
    // 125, pollution 187, env 907). Surplus never erases
    // industry and never goes negative.
    auto triple_green = sim::pollution_reading(1000, 1000, 3000, 1000);
    auto park_green = sim::pollution_reading(1000, 1000, 6500, 1000);
    auto huge_green = sim::pollution_reading(1000, 1000, 100000, 1000);
    assert(triple_green.pollution_milli == 250 &&
           triple_green.environment_milli == 875);
    assert(park_green.pollution_milli == 187 &&
           park_green.environment_milli == 907);
    assert(huge_green.pollution_milli == 125 &&
           huge_green.environment_milli == 938);
    assert(full_green.environment_milli >
           half_green.environment_milli);
    auto empty = sim::pollution_reading(0, 0, 0, 0);
    assert(empty.applied && empty.pollution_milli == 0 &&
           empty.environment_milli == 0);
    assert(!sim::pollution_reading(-1, 0, 0, 0).applied);
    std::printf("pollution founding=%lld/%lld industrial=%lld "
                "green env=%lld/%lld\n",
                (long long)founding.pollution_milli,
                (long long)founding.environment_milli,
                (long long)industrial.pollution_milli,
                (long long)half_green.environment_milli,
                (long long)full_green.environment_milli);
  }
  {
    // ADR 0011 slice 2: pollution drags environment need.
    // Exact fold: full effective env minus half pollution.
    assert(sim::environment_need_with_pollution(
               1000, 1000, 3000, 0, 1000) == 625);
    assert(sim::environment_need_with_pollution(
               1000, 1000, 0, 1000, 1000) == 1000);
    assert(sim::environment_need_with_pollution(
               100, 1000, 3000, 0, 1000) == 0);
    assert(sim::environment_need_with_pollution(
               1000, -1, 0, 0, 0) == 0);
    // Twin cities, equal homes/jobs/services except green:
    // pollution is derived (no snapshot change), summary
    // exposes it, and the green twin reads better env and
    // utility and grows faster over 12 months. (Green also
    // feeds the env service itself; the exact fold above
    // isolates the pollution term.)
    auto city = [](int64_t green) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.jobs[0] = 3000;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = 3000;
      dt.green_capacity[0] = green;
      dt.power_capacity[0] = 4000;
      dt.water_capacity[0] = 4000;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim green_city = city(3000);
    sim::Sim bare_city = city(0);
    auto g0 = sim::district_summaries(green_city.cohorts(),
                                      green_city.districts());
    auto b0 = sim::district_summaries(bare_city.cohorts(),
                                      bare_city.districts());
    assert(g0.size() == 1 && b0.size() == 1);
    assert(b0[0].pollution_milli == 750 &&
           g0[0].pollution_milli == 312);
    assert(g0[0].environment_milli > b0[0].environment_milli);
    assert(g0[0].utility_milli > b0[0].utility_milli);
    for (int i = 0; i < 3600 * 12; ++i) {
      green_city.tick();
      bare_city.tick();
    }
    assert(green_city.population() > bare_city.population());
    std::printf("pollution slice2 pol=%lld/%lld env=%lld/%lld "
                "util=%lld/%lld pop12=%lld/%lld\n",
                (long long)g0[0].pollution_milli,
                (long long)b0[0].pollution_milli,
                (long long)g0[0].environment_milli,
                (long long)b0[0].environment_milli,
                (long long)g0[0].utility_milli,
                (long long)b0[0].utility_milli,
                (long long)green_city.population(),
                (long long)bare_city.population());
  }
  {
    // ADR 0011 slice 3: pollution raises mortality.
    auto clean_m = sim::demographic_multipliers_for(500, 500, 0);
    auto dirty_m = sim::demographic_multipliers_for(500, 500, 750);
    assert(clean_m.death_milli == 1000 &&
           dirty_m.death_milli == 1150);
    assert(dirty_m.birth_milli == clean_m.birth_milli);
    // Health offsets but at equal coverage pollution still
    // reads worse; hostile pollution clamps to the band.
    assert(sim::demographic_multipliers_for(1000, 500, 750)
               .death_milli == 850);
    assert(sim::demographic_multipliers_for(0, 500, 99999)
               .death_milli == 1500);
    assert(sim::demographic_multipliers_for(500, 500, -5)
               .death_milli == 1000);
    auto deaths_year = [](int64_t pollution) {
      sim::CohortTable t;
      t.resize(6);
      for (int b = 0; b < 6; ++b) {
        t.age_band[b] = b;
        t.residents[b] = 100000;
      }
      std::vector<sim::DistrictDemography> rates = {
          {0, sim::demographic_multipliers_for(500, 500,
                                               pollution)}};
      int64_t births = 0, deaths = 0;
      for (int m = 1; m <= 12; ++m) {
        auto r = sim::cohort_monthly_step(
            &t, 42, static_cast<uint64_t>(m * 3600), 11, 8, -1,
            &rates);
        assert(r.applied && t.invariants_hold());
        births += r.births;
        deaths += r.deaths;
      }
      assert(t.total_residents() == 600000 + births - deaths);
      return deaths;
    };
    const int64_t clean_deaths = deaths_year(0);
    const int64_t dirty_deaths = deaths_year(750);
    assert(dirty_deaths > clean_deaths);
    std::printf("pollution slice3 deaths clean=%lld dirty=%lld\n",
                (long long)clean_deaths,
                (long long)dirty_deaths);
  }
  {
    // ADR 0012 slice 1: land value pure core.
    auto neutral = sim::land_value_reading(500, 500, 500, 500);
    assert(neutral.applied && neutral.value_milli == 600);
    auto prime = sim::land_value_reading(944, 943, 1000, 1000);
    auto blighted = sim::land_value_reading(427, 0, 200, 100);
    assert(prime.value_milli == 1437);
    assert(blighted.value_milli == 66);
    assert(prime.value_milli > neutral.value_milli &&
           neutral.value_milli > blighted.value_milli);
    assert(sim::land_value_reading(0, 0, 0, 0).value_milli == 0);
    assert(sim::land_value_reading(1000, 1000, 1000, 1000)
               .value_milli == 1500);
    assert(!sim::land_value_reading(-1, 500, 500, 500).applied);
    assert(!sim::land_value_reading(500, 500, 500, 1001).applied);
    std::printf("land value prime=%lld neutral=%lld "
                "blighted=%lld\n",
                (long long)prime.value_milli,
                (long long)neutral.value_milli,
                (long long)blighted.value_milli);
  }
  {
    // ADR 0012 slice 2: helpers exact, summary exposes land
    // value, zoning demand prefers the desirable district.
    assert(sim::employment_access_milli(0, 0) == 500);
    assert(sim::employment_access_milli(10, 0) == 1000);
    assert(sim::employment_access_milli(250, 500) == 500);
    assert(sim::employment_access_milli(9999, 500) == 1000);
    assert(sim::employment_access_milli(-5, -5) == 500);
    assert(sim::land_value_demand_factor_milli(0) == 500);
    assert(sim::land_value_demand_factor_milli(1000) == 1000);
    assert(sim::land_value_demand_factor_milli(2000) == 1500);
    assert(sim::land_value_demand_factor_milli(-100) == 500);
    assert(sim::land_value_demand_factor_milli(99999) == 1500);
    // Twin districts, equal residents/homes/utilities and
    // equal residential/commercial ceilings; district 0 is
    // fully serviced with jobs, district 1 bare. Civic
    // ceiling equals built in both so civic gap is zero.
    sim::CohortTable cohorts;
    cohorts.append_row(0);
    cohorts.append_row(1);
    cohorts.residents[0] = 500;
    cohorts.residents[1] = 500;
    cohorts.employed[0] = 300;
    cohorts.employed[1] = 0;
    sim::DistrictTable districts;
    districts.append_row(0);
    districts.append_row(1);
    for (int i = 0; i < 2; ++i) {
      districts.homes[i] = 1000;
      districts.power_capacity[i] = 1500;
      districts.water_capacity[i] = 1500;
    }
    districts.jobs[0] = 500;
    districts.food_capacity[0] = 1000;
    districts.health_capacity[0] = 1000;
    districts.education_capacity[0] = 1000;
    districts.leisure_capacity[0] = 1000;
    districts.safety_capacity[0] = 1000;
    districts.transport_capacity[0] = 1000;
    districts.green_capacity[0] = 1000;
    sim::ZoningTable zoning;
    zoning.rows.push_back(sim::ZoningRow{0, {10000, 5000, 7000}});
    zoning.rows.push_back(sim::ZoningRow{1, {10000, 5000, 0}});
    auto summaries =
        sim::district_summaries(cohorts, districts);
    assert(summaries.size() == 2);
    assert(summaries[0].land_value_milli >
           summaries[1].land_value_milli);
    assert(summaries[0].employment_access_milli == 1000);
    // ADR 0013 slice 2: district 1 reaches district 0's 500
    // jobs at distance 1 (x500): 250000/425 eligible = 588.
    assert(summaries[1].employment_access_milli == 588);
    sim::Sim twin = sim::Sim::restore(
        7, 0, cohorts, districts, /*treasury=*/500000, 100,
        1000, sim::ConstructionQueue{}, zoning);
    for (int i = 0; i < 3600; ++i) twin.tick();  // month 1
    int64_t queued[2] = {0, 0};
    for (const auto& r : twin.construction_queue().rows)
      if (r.district == 0 || r.district == 1)
        queued[r.district] += r.units_total - r.units_done;
    assert(queued[0] > queued[1]);
    // ADR 0013 slice 3: centrality. Pure band exact; land
    // value shifts +-100 around neutral; identical twins,
    // the central one (population mass anchored beside it)
    // reads higher land value and pays higher levy.
    assert(sim::centrality_milli(0) == 1000);
    assert(sim::centrality_milli(1000) == 500);
    assert(sim::centrality_milli(2000) == 333);
    assert(sim::centrality_milli(-5) == 1000);
    assert(sim::land_value_reading(500, 500, 500, 1000, 1000)
               .value_milli == 850);
    assert(sim::land_value_reading(500, 500, 500, 1000, 0)
               .value_milli == 650);
    assert(sim::land_value_reading(500, 500, 500, 1000)
               .value_milli == 750);
    {
      sim::CohortTable cc;
      cc.append_row(0); cc.append_row(1); cc.append_row(2);
      cc.residents = {1000, 1000, 10000};
      sim::DistrictTable cd2;
      cd2.append_row(0); cd2.append_row(1); cd2.append_row(2);
      cd2.grid_x[1] = 4; cd2.grid_y[1] = 0;   // far twin
      cd2.grid_x[2] = 0; cd2.grid_y[2] = 1;   // anchor mass
      cd2.homes[0] = 1000; cd2.homes[1] = 1000;
      cd2.power_capacity[0] = 1500; cd2.water_capacity[0] = 1500;
      cd2.power_capacity[1] = 1500; cd2.water_capacity[1] = 1500;
      auto cs = sim::district_summaries(cc, cd2);
      assert(cs.size() == 3);
      // Centre (333, 833) milli-cells: twin 0 distance 1166
      // -> 461, far twin distance 4500 -> 181.
      assert(cs[0].centrality_milli == 461);
      assert(cs[1].centrality_milli == 181);
      assert(cs[0].land_value_milli > cs[1].land_value_milli);
      assert(sim::land_value_levy_factor_milli(
                 cs[0].land_value_milli) >
             sim::land_value_levy_factor_milli(
                 cs[1].land_value_milli));
      std::vector<int64_t> actual{cs[0].land_value_milli,
                                  cs[1].land_value_milli, 1000};
      std::vector<int64_t> both_far{cs[1].land_value_milli,
                                    cs[1].land_value_milli, 1000};
      const int64_t tax_actual =
          sim::monthly_budget(0, 0, cd2,
                              sim::BudgetPolicy{100, 1000},
                              &actual)
              .property_tax;
      const int64_t tax_far =
          sim::monthly_budget(0, 0, cd2,
                              sim::BudgetPolicy{100, 1000},
                              &both_far)
              .property_tax;
      assert(tax_actual > tax_far);
      std::printf("centrality twin lv=%lld/%lld tax=%lld/%lld\n",
                  (long long)cs[0].land_value_milli,
                  (long long)cs[1].land_value_milli,
                  (long long)tax_actual, (long long)tax_far);
    }
    // ADR 0012 slice 3: levy scales by land-value band,
    // exact; absent/misaligned values keep the flat levy.
    assert(sim::land_value_levy_factor_milli(1000) == 1000);
    sim::DistrictTable levy;
    levy.append_row(0);
    levy.homes[0] = 1000;
    auto levy_at = [&levy](int64_t lv) {
      std::vector<int64_t> values{lv};
      return sim::monthly_budget(0, 0, levy,
                                 sim::BudgetPolicy{100, 1000},
                                 &values)
          .property_tax;
    };
    assert(levy_at(2000) == 1500);
    assert(levy_at(1000) == 1000);
    assert(levy_at(0) == 500);
    assert(levy_at(1429) == 1214);  // factor 1214 milli
    std::vector<int64_t> misaligned{2000, 2000};
    assert(sim::monthly_budget(0, 0, levy,
                               sim::BudgetPolicy{100, 1000},
                               &misaligned)
               .property_tax == 1000);
    std::printf("land value slice3 levy hi=%lld lo=%lld\n",
                (long long)levy_at(2000),
                (long long)levy_at(0));
    std::printf("land value slice2 lv=%lld/%lld queued=%lld/%lld\n",
                (long long)summaries[0].land_value_milli,
                (long long)summaries[1].land_value_milli,
                (long long)queued[0], (long long)queued[1]);
  }
  {
    // ADR 0013 slice 1: spiral placement + Manhattan
    // distance. First 9 cells pinned; 100 cells distinct;
    // duplicate cell breaks invariants (fail closed).
    const int32_t want[9][2] = {{0,0},{1,0},{1,1},{0,1},{-1,1},
                                {-1,0},{-1,-1},{0,-1},{1,-1}};
    for (int i = 0; i < 9; ++i) {
      auto c = sim::spiral_cell(i);
      assert(c.x == want[i][0] && c.y == want[i][1]);
    }
    assert(sim::spiral_cell(-5).x == 0 &&
           sim::spiral_cell(-5).y == 0);
    sim::DistrictTable geo;
    for (int d = 0; d < 100; ++d) geo.append_row(d);
    assert(geo.invariants_hold());
    assert(geo.grid_x[0] == 0 && geo.grid_y[0] == 0);
    assert(geo.grid_x[1] == 1 && geo.grid_y[1] == 0);
    assert(sim::grid_distance({0, 0}, {3, -4}) == 7);
    assert(sim::grid_distance({-2, 5}, {-2, 5}) == 0);
    geo.grid_x[1] = 0;
    geo.grid_y[1] = 0;  // collide with district 0
    assert(!geo.invariants_hold());
    // spiral_index inverts spiral_cell (tap picking).
    for (int64_t i = 0; i < 10000; ++i)
      assert(sim::spiral_index(sim::spiral_cell(i)) == i);
    for (int32_t r : {1, 2, 5, 50, 500}) {
      assert(sim::spiral_index({r, -r}) ==
             (2LL*r+1)*(2LL*r+1)-1);
      // district_at_ground: centre cell, neighbours, empty
      // land and hostile input fail closed (ADR 0019).
      assert(sim::district_at_ground(0, 0, 2) == 0);
      assert(sim::district_at_ground(300, 0, 2) == 1);
      assert(sim::district_at_ground(300, 300, 2) ==
             std::nullopt);
      assert(sim::district_at_ground(0, 0, 0) == std::nullopt);
      assert(sim::district_at_ground(
                 std::numeric_limits<double>::quiet_NaN(), 0, 2) ==
             std::nullopt);
      assert(sim::spiral_index({r, r}) ==
             (2LL*r-1)*(2LL*r-1) + (2LL*r-1));
    }
    // Objectives: exact completion + gaps, hostile clamp.
    {
      auto o0 = sim::evaluate_objectives(608, 479476, 943);
      assert(o0.completed == 0 && o0.next_id == 1);
      assert(o0.next_population_gap == 392);
      assert(o0.next_progress_permille == 608);
      auto o1 = sim::evaluate_objectives(6000, -5, 943);
      assert(o1.completed == 1 && o1.next_id == 2);
      assert(o1.next_treasury_gap == 5);
      // Solvency is the bottleneck: binary 0 while in debt.
      assert(o1.next_progress_permille == 0);
      auto oall = sim::evaluate_objectives(2000000, 10, 900);
      assert(oall.completed == sim::kObjectiveCount);
      assert(oall.next_id == 0);
      assert(oall.next_progress_permille == 1000);
      // Utility bottleneck: pop met, utility 300/600 -> 500.
      auto ou = sim::evaluate_objectives(20000, 0, 300);
      assert(ou.next_id == 3 && ou.next_progress_permille == 500);
      // Hostile huge population cannot overflow the ratio.
      auto obig = sim::evaluate_objectives(
          9000000000000000000LL, -1, 0);
      assert(obig.next_progress_permille == 0);
      auto oh = sim::evaluate_objectives(-10, -10, -10);
      assert(oh.completed == 0 && oh.next_population_gap == 1000);
      // Dilution hint (slice 6m): exact states --
      // founding city silent, healthy utility silent,
      // diluted utility at scale hints, hostile safe.
      assert(sim::utility_dilution_hint(500, 0).empty());
      assert(sim::utility_dilution_hint(999, 100).empty());
      assert(sim::utility_dilution_hint(1000, 600).empty());
      assert(sim::utility_dilution_hint(2009, 560) ==
             " hint=build-services");
      assert(sim::utility_dilution_hint(2470, 426) ==
             " hint=build-services");
      assert(sim::utility_dilution_hint(-5, -5).empty());
      // Named hint (slice 6q): weakest first, max 3,
      // silent when base hint is silent, none weak ->
      // bare hint.
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80}) ==
             " hint=build-services:green+transport+leisure");
      assert(sim::utility_dilution_hint_named(
                 500, 382, {0, 0, 0, 0, 0, 0, 0})
                 .empty());
      assert(sim::utility_dilution_hint_named(
                 6322, 650, {0, 0, 0, 0, 0, 0, 0})
                 .empty());
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500}) ==
             " hint=build-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {399, 500, 500, 500, 500, 500, 500}) ==
             " hint=build-services:food");
      // Slice 7d: power/water coverage named when short,
      // weakest-first across services+utilities; full
      // coverage (default) never named.
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500},
                 208, 1000) ==
             " hint=build-services:power");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80},
                 60, 70) ==
             " hint=build-services:power+water+green");
      // Slice 7g: maintenance hint. Worst condition
      // below 700 appends maintain-services beside the
      // build hint; at/above 700 (incl. default) silent;
      // silent whenever the base hint is silent.
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500},
                 1000, 1000, 699) ==
             " hint=build-services"
             " hint=maintain-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500},
                 1000, 1000, 700) ==
             " hint=build-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80},
                 1000, 1000, 568) ==
             " hint=build-services:green+transport+leisure"
             " hint=maintain-services");
      // Slice 7m: pacing hint. Strong housing (>=700)
      // beside weak named services appends pace-growth
      // (7k/7l: growth outpacing services decays
      // utility however large the rounds); weak
      // housing, no weak service, or default silent.
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80},
                 1000, 1000, 1000, 800) ==
             " hint=build-services:green+transport+leisure"
             " hint=pace-growth");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80},
                 1000, 1000, 1000, 699) ==
             " hint=build-services:green+transport+leisure");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500},
                 1000, 1000, 1000, 900) ==
             " hint=build-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80},
                 1000, 1000, 568, 800) ==
             " hint=build-services:green+transport+leisure"
             " hint=maintain-services hint=pace-growth");
      assert(sim::utility_dilution_hint_named(
                 6322, 650, {0, 0, 0, 0, 0, 0, 0},
                 1000, 1000, 0)
                 .empty());
      // Slice 7t: staffing hint. Worst staffing below
      // 500 appends staff-services (7s: oversized
      // capacity dilutes the shared pool, more capacity
      // backfires); at/above 500 (incl. default) silent;
      // composes after maintain/pace legs; silent when
      // the base hint is silent.
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500},
                 1000, 1000, 1000, 0, 499) ==
             " hint=build-services"
             " hint=staff-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {500, 500, 500, 500, 500, 500, 500},
                 1000, 1000, 1000, 0, 500) ==
             " hint=build-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 382,
                 {380, 680, 710, 90, 95, 85, 80},
                 1000, 1000, 568, 800, 120) ==
             " hint=build-services:green+transport+leisure"
             " hint=maintain-services hint=pace-growth"
             " hint=staff-services");
      assert(sim::utility_dilution_hint_named(
                 6322, 650, {0, 0, 0, 0, 0, 0, 0},
                 1000, 1000, 1000, 0, 0)
                 .empty());
      // Slice 8l levy burden curve exacts: default
      // 1/home = 50, 10/home = 500, saturating to 750
      // at the 50/home cap; hostile clamps.
      assert(sim::levy_burden_milli(0) == 0);
      assert(sim::levy_burden_milli(1000) == 50);
      assert(sim::levy_burden_milli(10000) == 500);
      assert(sim::levy_burden_milli(25000) == 593);
      assert(sim::levy_burden_milli(50000) == 750);
      assert(sim::levy_burden_milli(-100) == 0);
      assert(sim::levy_burden_milli(999999) == 750);
      // Slice 8w income-scaled probe: reference income
      // reproduces 8l, rich halves, poor doubles/caps.
      assert(sim::levy_burden_income_scaled_milli(
                 10000, 1500000) == 500);
      assert(sim::levy_burden_income_scaled_milli(
                 10000, 3000000) == 250);
      assert(sim::levy_burden_income_scaled_milli(
                 10000, 750000) == 1000);
      assert(sim::levy_burden_income_scaled_milli(
                 1000, 0) == 100);
      assert(sim::levy_burden_income_scaled_milli(
                 0, 3000000) == 0);
      assert(sim::levy_burden_income_scaled_milli(
                 50000, -5) == 1000);
      // Slice 8i levy hint: silent founding/low levy,
      // named at scale + high levy, hostile silent.
      assert(sim::levy_burden_hint(49999, 25000).empty());
      assert(sim::levy_burden_hint(50000, 9999).empty());
      assert(sim::levy_burden_hint(50000, 10000) ==
             " hint=levy-slows-growth");
      assert(sim::levy_burden_hint(1081053, 25000) ==
             " hint=levy-slows-growth");
      assert(sim::levy_burden_hint(-1, -1).empty());
      // Tracker: baseline silent, growth announces once,
      // regression + re-meet never re-announces, hostile clamp.
      sim::ObjectiveTracker tr;
      assert(tr.observe(2) == 0 && tr.announced == 2);
      assert(tr.observe(2) == 0);
      assert(tr.observe(4) == 2 && tr.announced == 4);
      assert(tr.observe(1) == 0 && tr.announced == 4);
      assert(tr.observe(4) == 0);
      assert(tr.observe(99) == sim::kObjectiveCount - 4);
      assert(tr.observe(-5) == 0);
      sim::ObjectiveTracker fresh;
      assert(fresh.observe(0) == 0);
      assert(fresh.observe(1) == 1);
      // Grant core (slice 5a): exact amounts, cap, anti-farm.
      assert(sim::objective_grant_for_id(1) == 25000);
      assert(sim::objective_grant_for_id(2) == 125000);
      assert(sim::objective_grant_for_id(3) == 250000);
      assert(sim::objective_grant_for_id(4) == 500000);
      assert(sim::objective_grant_for_id(7) == 500000);
      assert(sim::objective_grant_for_id(0) == 0);
      assert(sim::objective_grant_for_id(99) == 0);
      assert(sim::objective_grant_for_id(-3) == 0);
      assert(sim::objective_toast_pack(1) ==
             (1 | (25000LL << 8)));
      assert(sim::objective_toast_pack(7) ==
             (7 | (500000LL << 8)));
      assert(sim::objective_toast_pack(0) == 0);
      assert(sim::objective_toast_pack(99) == 0);
      assert(sim::objective_toast_pack(-1) == 0);
      auto g0 = sim::objective_grant_due(0, 0);
      assert(g0.amount == 0 && g0.new_paid == 0);
      auto g1 = sim::objective_grant_due(0, 1);
      assert(g1.amount == 25000 && g1.new_paid == 1);
      // Regression/re-meet never re-pays; mark never retreats.
      auto g2 = sim::objective_grant_due(1, 0);
      assert(g2.amount == 0 && g2.new_paid == 1);
      auto g3 = sim::objective_grant_due(1, 1);
      assert(g3.amount == 0 && g3.new_paid == 1);
      // Multi-objective jump pays each id once, exact sum.
      auto g4 = sim::objective_grant_due(1, 4);
      assert(g4.amount == 125000 + 250000 + 500000);
      assert(g4.new_paid == 4);
      // Hostile marks clamp to [0, count], never overflow.
      auto g5 = sim::objective_grant_due(-9, 99);
      assert(g5.new_paid == sim::kObjectiveCount);
      assert(g5.amount ==
             25000 + 125000 + 250000 + 4 * 500000);
      auto g6 = sim::objective_grant_due(99, 99);
      assert(g6.amount == 0 &&
             g6.new_paid == sim::kObjectiveCount);
      // Expansion quote (ADR 0026 slice 1): district 2 at
      // 1k pop / 50k, scaling +1k pop and +50k per district.
      auto e0 = sim::expansion_quote(2, 999, 500000);
      assert(e0.next_district == 2 && !e0.eligible);
      assert(e0.population_needed == 1000 && e0.cost == 50000);
      auto e1 = sim::expansion_quote(2, 1000, 50000);
      assert(e1.eligible && e1.affordable);
      auto e2 = sim::expansion_quote(2, 1000, 49999);
      assert(e2.eligible && !e2.affordable);
      auto e3 = sim::expansion_quote(5, 3999, 999999);
      assert(e3.next_district == 5 && !e3.eligible);
      assert(e3.population_needed == 4000 && e3.cost == 200000);
      assert(sim::expansion_quote(5, 4000, 200000).eligible);
      // Cap and hostile inputs fail closed / clamp.
      assert(!sim::expansion_quote(64, 10000000, 99999999)
                  .eligible);
      assert(sim::expansion_quote(63, 62000, 3100000).eligible);
      auto e4 = sim::expansion_quote(-3, -100, -1);
      assert(e4.next_district == 2 && !e4.eligible &&
             !e4.affordable);
      // HUD line (slice 3b) mirrors the quote exactly;
      // slice 6d hint names the next action per state:
      // affordable-but-not-eligible says grow by building
      // (slice 6c: waiting asymptotes below the gate).
      assert(sim::expansion_line(2, 999, 500000) ==
             "expansion: next D2 need pop 1000 (have 999) "
             "cost 50k eligible=0 affordable=1 "
             "hint=grow-build-homes+jobs");
      assert(sim::expansion_line(2, 1000, 49999) ==
             "expansion: next D2 need pop 1000 (have 1000) "
             "cost 50k eligible=1 affordable=0 "
             "hint=save-for-founding");
      assert(sim::expansion_line(2, 1000, 50000) ==
             "expansion: next D2 need pop 1000 (have 1000) "
             "cost 50k eligible=1 affordable=1 "
             "hint=found-now");
      assert(sim::expansion_line(64, 100000, 999999) ==
             "expansion: district cap 64 reached");
      assert(sim::expansion_line(-3, -100, -1) ==
             "expansion: next D2 need pop 1000 (have 0) "
             "cost 50k eligible=0 affordable=0 "
             "hint=grow-and-save");
      // Empty-district seeding hint (slice 5): missing
      // pieces named, inhabited district silent.
      assert(sim::district_seed_hint(0, 0, 0, 0) ==
             " hint=build-homes+jobs+services");
      assert(sim::district_seed_hint(0, 10, 0, 0) ==
             " hint=build-jobs+services");
      assert(sim::district_seed_hint(0, 10, 5, 0) ==
             " hint=build-services");
      assert(sim::district_seed_hint(0, 10, 5, 3) ==
             " hint=seeded-waiting-residents");
      assert(sim::district_seed_hint(1, 0, 0, 0) ==
             " hint=build-homes+jobs+services");
      assert(sim::district_seed_hint(
                 sim::kSeedMaxResidents + 1, 0, 0, 0)
                 .empty());
      assert(sim::district_seed_hint(-5, -1, -2, -3) ==
             " hint=build-homes+jobs+services");
      // Queued pieces read building-, never re-asked
      // (slice 5b); mixed missing+building both named.
      assert(sim::district_seed_hint(0, 0, 0, 0, 10, 0, 0) ==
             " hint=build-jobs+services building-homes");
      assert(sim::district_seed_hint(0, 0, 0, 0, 10, 5, 3) ==
             " hint=building-homes+jobs+services");
      assert(sim::district_seed_hint(0, 10, 0, 0, 0, 5, 0) ==
             " hint=build-services building-jobs");
      assert(sim::district_seed_hint(0, 10, 5, 3, 10, 5, 3) ==
             " hint=seeded-waiting-residents");
      assert(sim::district_seed_hint(0, 0, 0, 0, -1, -2, -3) ==
             " hint=build-homes+jobs+services");
      // Seed bundle (slice 6a): only missing pieces, at
      // the slice-5c proven amounts; built/queued pieces
      // skipped, inhabited district all-zero.
      {
        const auto full = sim::district_seed_bundle(0, 0, 0, 0);
        assert(full.homes == 500 && full.jobs == 300 &&
               full.food == 500 && full.health == 500 &&
               full.education == 500 && full.leisure == 500 &&
               full.safety == 500 && full.transport == 500 &&
               full.green == 500 && full.power == 500 &&
               full.water == 500 && !full.empty());
        const auto partial =
            sim::district_seed_bundle(0, 10, 0, 0, 0, 5, 0);
        assert(partial.homes == 0 && partial.jobs == 0 &&
               partial.food == 500 && partial.water == 500);
        assert(sim::district_seed_bundle(0, 10, 5, 3).empty());
        assert(sim::district_seed_bundle(0, 0, 0, 0, 10, 5, 3)
                   .empty());
        assert(!sim::district_seed_bundle(1, 0, 0, 0)
                    .empty());
        assert(sim::district_seed_bundle(
                   sim::kSeedMaxResidents + 1, 0, 0, 0)
                   .empty());
        const auto hostile =
            sim::district_seed_bundle(-5, -1, -2, -3, -1, -2, -3);
        assert(hostile.homes == 500 && hostile.jobs == 300 &&
               hostile.food == 500);
      }
      // Seed wiring (slice 6b): bundle -> commands exact,
      // queue marker expands against live state only for
      // missing pieces; duplicate pending seed rejected;
      // inhabited district expands to zero pieces.
      {
        sim::SeedBundle bundle;
        bundle.homes = 500;
        bundle.power = 500;
        bundle.water = -1;  // hostile piece skipped
        const auto cmds =
            sim::seed_bundle_commands(bundle, 2, 99);
        assert(cmds.size() == 2);
        assert(cmds[0].type == sim::CommandType::kBuildHomes &&
               cmds[0].amount == 500 && cmds[0].district == 2 &&
               cmds[0].tick == 99);
        assert(cmds[1].type ==
               sim::CommandType::kAddPowerCapacity);
        assert(sim::seed_bundle_commands(bundle, -1, 99)
                   .empty());
        // Empty D2 with food already built: seed orders
        // the other ten pieces (slice 6r: all seven
        // services plus homes/jobs/power/water).
        sim::CohortTable cohorts;
        cohorts.append_row(0);
        cohorts.residents[0] = 1000;
        sim::DistrictTable districts;
        districts.append_row(0);
        districts.append_row(1);
        districts.append_row(2);
        districts.homes[0] = 1000;
        districts.food_capacity[2] = 500;
        auto city = sim::Sim::restore(
            42, 0, cohorts, districts, 500000, 100, 1000,
            sim::ConstructionQueue{}, sim::ZoningTable{},
            sim::PlacementGrid(3), {}, sim::RoadGrid(3), 1);
        sim::PlayerCommandQueue q;
        assert(!q.push_tool(sim::PlayerTool::kSeedDistrict,
                            2, 1));
        assert(!q.push_tool(sim::PlayerTool::kSeedDistrict,
                            -1, 0));
        assert(q.push_tool(sim::PlayerTool::kSeedDistrict,
                           2, 0));
        assert(!q.push_tool(sim::PlayerTool::kSeedDistrict,
                            2, 0));
        assert(q.size() == 1);
        assert(q.drain_into(city, 1) == 10);
        const auto outcome = q.take_seed_outcome();
        assert(outcome && outcome->district == 2 &&
               outcome->pieces == 10);
        assert(!q.take_seed_outcome());
        city.tick();
        assert(city.queued_units() ==
               500 + 300 + 500 * 8);
        // Inhabited district: zero pieces, no commands.
        assert(q.push_tool(sim::PlayerTool::kSeedDistrict,
                           0, 0));
        assert(q.drain_into(city, 2) == 0);
        const auto inhabited = q.take_seed_outcome();
        assert(inhabited && inhabited->pieces == 0);
        // Unknown district also expands to zero.
        assert(q.push_tool(sim::PlayerTool::kSeedDistrict,
                           9, 0));
        assert(q.drain_into(city, 3) == 0);
      }
      // Expansion command (ADR 0026 slice 2): founding
      // pair 0+1, pop/treasury gates exact, stale id and
      // nonzero amount fail closed, snapshot keeps row 2.
      {
        auto expand_city = [](int64_t pop, int64_t money) {
          sim::CohortTable cohorts;
          cohorts.append_row(0);
          cohorts.residents[0] = pop;
          cohorts.employed[0] = pop / 2;
          sim::DistrictTable districts;
          districts.append_row(0);
          districts.append_row(1);
          districts.homes[0] = 800;
          districts.homes[1] = 200;
          return sim::Sim::restore(
              42, 0, cohorts, districts, money, 100, 1000,
              sim::ConstructionQueue{}, sim::ZoningTable{},
              sim::PlacementGrid(2), {}, sim::RoadGrid(2), 1);
        };
        auto young = expand_city(999, 500000);
        young.enqueue({1, sim::CommandType::kFoundDistrict,
                       0, 2});
        young.tick();
        assert(young.districts().size() == 2);
        assert(young.treasury() == 500000);
        assert(young.last_expansion().reason == 2);
        auto broke = expand_city(1000, 49999);
        broke.enqueue({1, sim::CommandType::kFoundDistrict,
                       0, 2});
        broke.tick();
        assert(broke.districts().size() == 2);
        assert(broke.last_expansion().reason == 3);
        auto city = expand_city(1000, 50000);
        city.enqueue({1, sim::CommandType::kFoundDistrict,
                      1, 2});  // nonzero amount: refuse
        city.tick();
        assert(city.districts().size() == 2);
        assert(city.last_expansion().reason == 1);
        city.enqueue({2, sim::CommandType::kFoundDistrict,
                      0, 2});
        city.tick();
        assert(city.districts().size() == 3);
        assert(city.districts().district[2] == 2);
        assert(city.treasury() == 0);  // exact 50k cost
        assert(city.last_expansion().reason == 0);
        assert(city.last_expansion().cost == 50000);
        assert(city.placement().district_count() == 3);
        assert(city.roads().district_count() == 3);
        const auto cell = sim::spiral_cell(2);
        assert(city.districts().grid_x[2] == cell.x &&
               city.districts().grid_y[2] == cell.y);
        // Stale double-tap: same id now mismatches next=3.
        city.enqueue({3, sim::CommandType::kFoundDistrict,
                      0, 2});
        city.tick();
        assert(city.districts().size() == 3);
        assert(city.last_expansion().reason == 1);
        // No snapshot change needed: AVDT row + placement
        // count persist, hash identical after round-trip.
        auto bytes = sim::encode_snapshot(
            sim::snapshot_of(city, city.seed()));
        sim::Snapshot back;
        assert(sim::decode_snapshot(bytes.data(),
                                    bytes.size(), &back));
        assert(back.state_hash == city.state_hash());
        assert(back.districts.size() == 3);
      // Expansion guard: build/zone/road into
      // an unfounded district >1 mutate and spend
      // nothing (no auto-created land bypassing the
      // gate); founding pair 0/1 still auto-creates.
      {
        auto guarded = expand_city(500, 500000);
        const int64_t money0 = guarded.treasury();
        guarded.enqueue({1, sim::CommandType::kBuildHomes,
                         100, 5});
        guarded.enqueue({1,
                         sim::CommandType::kZoneResidential,
                         1000, 5});
        guarded.enqueue({1, sim::CommandType::kPaveRoad,
                         1 + 2 * 64 + 3 * 4096, 5});
        guarded.tick();
        assert(guarded.districts().size() == 2);
        assert(guarded.treasury() == money0);
        assert(guarded.population() == 500);
        assert(guarded.queued_units() == 0);
        assert(guarded.last_construction().built == 0);
        // After founding district 2 the same build works.
        auto opened = expand_city(1000, 500000);
        opened.enqueue({1, sim::CommandType::kFoundDistrict,
                        0, 2});
        opened.enqueue({2, sim::CommandType::kBuildHomes,
                        100, 2});
        opened.tick(); opened.tick();
        assert(opened.districts().size() == 3);
        assert(opened.queued_units() == 100);
      }
      // Seeded D2 gains residents (ADR 0026 slice 5
      // follow-through): the hint promises
      // seeded-waiting-residents, so prove the wait ends.
      // Player path only: found D2, build homes + jobs +
      // food/health/education + power/water there, run
      // six months; settlers must arrive (empty-district
      // bonus), stay within housing capacity, and the
      // seed hint must clear once inhabited.
      {
        auto seeded = expand_city(1000, 500000);
        seeded.enqueue({1, sim::CommandType::kFoundDistrict,
                        0, 2});
        seeded.tick();
        assert(seeded.districts().size() == 3);
        seeded.enqueue({2, sim::CommandType::kBuildHomes,
                        500, 2});
        seeded.enqueue({2, sim::CommandType::kAddJobs, 300, 2});
        seeded.enqueue({2, sim::CommandType::kAddFoodCapacity,
                        500, 2});
        seeded.enqueue(
            {2, sim::CommandType::kAddHealthCapacity, 500, 2});
        seeded.enqueue(
            {2, sim::CommandType::kAddEducationCapacity,
             500, 2});
        seeded.enqueue(
            {2, sim::CommandType::kAddPowerCapacity, 500, 2});
        seeded.enqueue(
            {2, sim::CommandType::kAddWaterCapacity, 500, 2});
        for (int i = 0; i < 6 * 3600; ++i) seeded.tick();
        const auto sums = sim::district_summaries(
            seeded.cohorts(), seeded.districts());
        assert(sums.size() == 3);
        assert(sums[2].district == 2);
        assert(sums[2].homes == 500 && sums[2].jobs == 300);
        assert(sums[2].residents > 0);
        assert(sums[2].residents <= sums[2].homes * 3);
        assert(sim::district_seed_hint(
                   sums[2].residents, sums[2].homes,
                   sums[2].jobs, 500)
                   .empty());
        std::printf("seeded D2 residents=%lld\n",
                    static_cast<long long>(sums[2].residents));
        // Pacing probe (slice 6c): six more months must
        // not collapse D2, and the D3 expansion gate must
        // stay a reachable horizon, not a dead end: quote
        // fields mirror live pop/treasury exactly and the
        // population gap does not widen month over month.
        int64_t prev_gap = -1;
        for (int month = 0; month < 6; ++month) {
          for (int i = 0; i < 3600; ++i) seeded.tick();
          const auto now = sim::district_summaries(
              seeded.cohorts(), seeded.districts());
          const auto quote = sim::expansion_quote(
              3, seeded.population(), seeded.treasury());
          assert(quote.next_district == 3);
          assert(quote.population_needed == 2000);
          assert(quote.cost == 100000);
          assert(quote.eligible ==
                 (seeded.population() >= 2000));
          assert(quote.affordable ==
                 (seeded.treasury() >= 100000));
          const int64_t gap =
              quote.population_needed - seeded.population();
          if (prev_gap >= 0) assert(gap <= prev_gap);
          prev_gap = gap;
          assert(now[2].residents > 0);
          assert(now[2].residents <= now[2].homes * 3);
          std::printf(
              "pacing m%d D2=%lld pop=%lld treasury=%lld "
              "gap=%lld eligible=%d affordable=%d\n",
              month + 7,
              static_cast<long long>(now[2].residents),
              static_cast<long long>(seeded.population()),
              static_cast<long long>(seeded.treasury()),
              static_cast<long long>(gap),
              quote.eligible ? 1 : 0,
              quote.affordable ? 1 : 0);
        }
        // Treasury-surplus probe (slice 6e): decompose
        // the month-12 budget so the ~40k/month surplus
        // is explained, not just observed. Invariants:
        // decomposition sums exactly, city is solvent
        // and net-positive, and the D3 founding cost is
        // only a few months of surplus (money must not
        // be the pacing constraint, slice 6c) -- the
        // printed split is the balance evidence [GT].
        {
          const auto& b = seeded.last_budget();
          std::printf(
              "treasury probe m12 tax=%lld property=%lld "
              "fares=%lld upkeep=%lld interest=%lld "
              "net=%lld balance=%lld\n",
              static_cast<long long>(b.tax_revenue),
              static_cast<long long>(b.property_tax),
              static_cast<long long>(b.fare_revenue),
              static_cast<long long>(b.upkeep),
              static_cast<long long>(b.debt_interest),
              static_cast<long long>(b.net),
              static_cast<long long>(b.balance_after));
          assert(b.applied && !b.deficit);
          assert(b.net == b.tax_revenue + b.property_tax +
                              b.fare_revenue - b.upkeep -
                              b.debt_interest);
          assert(b.net > 0 && b.upkeep > 0);
          assert(b.debt_interest == 0);
          // Founding D3 (100000) costs under four months
          // of surplus at this size.
          assert(100000 < 4 * b.net);
          // Balance-decision probe (slice 6f): which knob
          // can make money bind without a death spiral?
          // Upkeep multipliers on this month: revenue is
          // fixed, so net(x) = revenue - x*upkeep. Even
          // x4 leaves a large surplus here, and the
          // founding town (revenue ~46000, upkeep ~12300
          // in shell logs) flips negative near x4, so a
          // uniform upkeep raise cannot bind here while
          // keeping the founding town solvent.
          const int64_t revenue = b.tax_revenue +
              b.property_tax + b.fare_revenue;
          for (int64_t x = 1; x <= 8; ++x)
            std::printf(
                "balance probe upkeep x%lld net=%lld\n",
                static_cast<long long>(x),
                static_cast<long long>(revenue -
                                       x * b.upkeep));
          assert(revenue - 4 * b.upkeep > b.net / 2);
          assert(revenue - 8 * b.upkeep < 0);
          // Construction knob: exact seed-bundle cost
          // from unit costs (kinds 0,1,2..10; slice 6r
          // added leisure/safety/transport/green).
          const int64_t bundle_cost =
              500 * sim::construction_unit_cost(0) +
              300 * sim::construction_unit_cost(1) +
              500 * (sim::construction_unit_cost(2) +
                     sim::construction_unit_cost(3) +
                     sim::construction_unit_cost(4) +
                     sim::construction_unit_cost(5) +
                     sim::construction_unit_cost(6) +
                     sim::construction_unit_cost(7) +
                     sim::construction_unit_cost(8) +
                     sim::construction_unit_cost(9) +
                     sim::construction_unit_cost(10));
          std::printf(
              "balance probe bundle=%lld months_x1=%lld "
              "months_x5=%lld months_x10=%lld\n",
              static_cast<long long>(bundle_cost),
              static_cast<long long>(bundle_cost / b.net),
              static_cast<long long>(5 * bundle_cost /
                                     b.net),
              static_cast<long long>(10 * bundle_cost /
                                     b.net));
          // At x1 costs a whole district seed cost
          // under one month of surplus; the x5 tune
          // (2027-01-02) plus slice 6r's four services
          // puts the bundle at 169000, between four and
          // five months of surplus -- money binds on
          // expansion builds, upkeep unchanged.
          assert(bundle_cost == 169000);
          assert(bundle_cost > 4 * b.net);
          assert(bundle_cost < 5 * b.net);
          // Objective-grant review vs x5 (same slice):
          // grant 1 (25000 at pop 1000) covers under a
          // quarter of one seed bundle, so it cannot
          // refill the construction constraint; grant 2
          // (125000 at pop 5000) covers about one bundle
          // plus founding share at a much larger city.
          // Grants stay unchanged [GT].
          assert(sim::objective_grant_for_id(1) == 25000);
          assert(4 * sim::objective_grant_for_id(1) <
                 bundle_cost);
          assert(sim::objective_grant_for_id(2) == 125000);
          assert(sim::objective_grant_for_id(2) <
                 bundle_cost + 50000);
        }
        // Seeding alone asymptotes below the D3 gate
        // (pop 1573 at month 12, gap closing ~4/month):
        // the gate must still be reachable by ordinary
        // play, so a second build round in D2 (same
        // amounts the seed bundle orders) has to carry
        // the city over 2000 and founding D3 must then
        // succeed at the exact quoted cost.
        const int64_t tick_now =
            static_cast<int64_t>(seeded.tick_count());
        seeded.enqueue({tick_now + 1,
                        sim::CommandType::kBuildHomes, 500, 2});
        seeded.enqueue({tick_now + 1,
                        sim::CommandType::kAddJobs, 300, 2});
        seeded.enqueue({tick_now + 1,
                        sim::CommandType::kAddFoodCapacity,
                        500, 2});
        seeded.enqueue({tick_now + 1,
                        sim::CommandType::kAddHealthCapacity,
                        500, 2});
        seeded.enqueue(
            {tick_now + 1,
             sim::CommandType::kAddEducationCapacity, 500, 2});
        seeded.enqueue({tick_now + 1,
                        sim::CommandType::kAddPowerCapacity,
                        500, 2});
        seeded.enqueue({tick_now + 1,
                        sim::CommandType::kAddWaterCapacity,
                        500, 2});
        for (int i = 0; i < 6 * 3600; ++i) seeded.tick();
        const auto grown = sim::district_summaries(
            seeded.cohorts(), seeded.districts());
        const auto d3 = sim::expansion_quote(
            3, seeded.population(), seeded.treasury());
        std::printf(
            "pacing m18 D2=%lld pop=%lld treasury=%lld "
            "eligible=%d affordable=%d\n",
            static_cast<long long>(grown[2].residents),
            static_cast<long long>(seeded.population()),
            static_cast<long long>(seeded.treasury()),
            d3.eligible ? 1 : 0, d3.affordable ? 1 : 0);
        assert(grown[2].residents > 626);
        assert(d3.eligible && d3.affordable);
        const int64_t money_before = seeded.treasury();
        seeded.enqueue({static_cast<int64_t>(
                            seeded.tick_count()) + 1,
                        sim::CommandType::kFoundDistrict, 0, 3});
        seeded.tick();
        assert(seeded.districts().size() == 4);
        assert(seeded.last_expansion().reason == 0);
        assert(seeded.last_expansion().cost == 100000);
        assert(money_before - seeded.treasury() >= 100000);
        // Larger-city balance probe (slice 6e): seed D3
        // with the bundle amounts and run a year; does
        // net per resident hold as the city grows, or
        // does upkeep catch up? Printed split is the
        // evidence; invariants only (solvent, exact
        // decomposition, D3 inhabited).
        {
          const int64_t t3 =
              static_cast<int64_t>(seeded.tick_count()) + 1;
          seeded.enqueue({t3, sim::CommandType::kBuildHomes,
                          500, 3});
          seeded.enqueue(
              {t3, sim::CommandType::kAddJobs, 300, 3});
          seeded.enqueue({t3,
                          sim::CommandType::kAddFoodCapacity,
                          500, 3});
          seeded.enqueue(
              {t3, sim::CommandType::kAddHealthCapacity,
               500, 3});
          seeded.enqueue(
              {t3, sim::CommandType::kAddEducationCapacity,
               500, 3});
          seeded.enqueue(
              {t3, sim::CommandType::kAddPowerCapacity, 500,
               3});
          seeded.enqueue(
              {t3, sim::CommandType::kAddWaterCapacity, 500,
               3});
          for (int i = 0; i < 12 * 3600; ++i) seeded.tick();
          const auto sums3 = sim::district_summaries(
              seeded.cohorts(), seeded.districts());
          const auto& b = seeded.last_budget();
          std::printf(
              "treasury probe m30 pop=%lld D3=%lld tax=%lld "
              "property=%lld upkeep=%lld net=%lld "
              "balance=%lld\n",
              static_cast<long long>(seeded.population()),
              static_cast<long long>(sums3[3].residents),
              static_cast<long long>(b.tax_revenue),
              static_cast<long long>(b.property_tax),
              static_cast<long long>(b.upkeep),
              static_cast<long long>(b.net),
              static_cast<long long>(b.balance_after));
          assert(sums3.size() == 4);
          assert(sums3[3].residents > 100);
          assert(b.applied && !b.deficit && b.net > 0);
          assert(b.net == b.tax_revenue + b.property_tax +
                              b.fare_revenue - b.upkeep -
                              b.debt_interest);
        }
      }
      }
      // Shell-start playable-loop probe (slice 6h):
      // exact founding city the Android shell restores
      // (pop 500, treasury 240778 after x5 prebuilt +
      // roads, zoning above built in D0). Idle player,
      // no commands for 24 months: does the founding
      // buffer survive the auto-builder, does pop reach
      // the D2 gate (1000) on its own, and is founding
      // D2 + seeding it affordable when it does?
      // Printed trajectory is the evidence [GT].
      {
        auto shell_start = []() {
          sim::CohortTable cohorts;
          cohorts.append_row(0);
          cohorts.residents[0] = 400;
          cohorts.append_row(1);
          cohorts.residents[1] = 100;
          sim::DistrictTable districts;
          districts.append_row(0);
          districts.homes[0] = 800;
          districts.jobs[0] = 240;
          districts.append_row(1);
          districts.homes[1] = 200;
          districts.jobs[1] = 60;
          for (size_t i = 0; i < districts.size(); ++i) {
            const int64_t cap = i == 0 ? 800 : 200;
            districts.food_capacity[i] = cap;
            districts.health_capacity[i] = cap;
            districts.education_capacity[i] = cap;
            districts.leisure_capacity[i] = cap;
            districts.safety_capacity[i] = cap;
            districts.transport_capacity[i] = cap;
            districts.green_capacity[i] = cap;
            districts.power_capacity[i] =
                districts.homes[i] + districts.jobs[i];
            districts.water_capacity[i] =
                districts.power_capacity[i];
          }
          sim::ZoningTable zoning;
          zoning.rows.push_back({0, {1200, 400, 7000}});
          zoning.rows.push_back({1, {200, 60, 1400}});
          sim::PlacementGrid grid(2);
          sim::RoadGrid roads(2);
          roads.add_segment(grid, 0, 4, 32, 59, 32);
          roads.add_segment(grid, 0, 32, 4, 32, 59);
          return sim::Sim::restore(
              42, 0, cohorts, districts,
              sim::kFoundingTreasury - 259000 - 222, 100,
              1000, sim::ConstructionQueue{}, zoning, grid,
              {}, roads);
        };
        auto idle = shell_start();
        assert(idle.population() == 500);
        assert(idle.treasury() == 240778);
        int64_t gate_month = -1;
        for (int month = 1; month <= 24; ++month) {
          for (int i = 0; i < 3600; ++i) idle.tick();
          const auto quote = sim::expansion_quote(
              2, idle.population(), idle.treasury());
          if (gate_month < 0 && quote.eligible &&
              quote.affordable)
            gate_month = month;
          std::printf(
              "shell-start idle m%d pop=%lld treasury=%lld "
              "net=%lld queued=%lld eligible=%d "
              "affordable=%d\n",
              month,
              static_cast<long long>(idle.population()),
              static_cast<long long>(idle.treasury()),
              static_cast<long long>(
                  idle.last_budget().net),
              static_cast<long long>(idle.queued_units()),
              quote.eligible ? 1 : 0,
              quote.affordable ? 1 : 0);
          // Founding buffer must never be auto-spent
          // into debt by zoning alone.
          assert(idle.treasury() >= 0);
          assert(!idle.last_budget().deficit);
        }
        std::printf("shell-start gate_month=%lld\n",
                    static_cast<long long>(gate_month));
        // Judgement locks [GT]: idle founding town is
        // solvent from month 1 (net > 0, buffer grows,
        // never auto-spent into debt) and reaches the
        // D2 gate unaided at month 4 -- but idle pop
        // asymptotes below the D3 gate (1678 at month
        // 24), so expansion past D2 requires player
        // building, not waiting.
        assert(gate_month == 4);
        assert(idle.population() > 1600 &&
               idle.population() < 2000);
        assert(idle.treasury() > 1000000);
        // Active leg from the same start: at the gate,
        // founding D2 (50000) plus the full seed bundle
        // (169000 after slice 6r) must be affordable from the
        // month-4 treasury with buffer to spare, and
        // every bundle piece must queue (no partial
        // build silently short-changing the seed).
        auto active = shell_start();
        for (int i = 0; i < 4 * 3600; ++i) active.tick();
        assert(active.population() >= 1000);
        const int64_t gate_treasury = active.treasury();
        assert(gate_treasury >= 50000 + 169000);
        const int64_t t0 =
            static_cast<int64_t>(active.tick_count()) + 1;
        active.enqueue({t0, sim::CommandType::kFoundDistrict,
                        0, 2});
        active.tick();
        assert(active.districts().size() == 3);
        assert(active.last_expansion().reason == 0);
        const int64_t t1 =
            static_cast<int64_t>(active.tick_count()) + 1;
        active.enqueue({t1, sim::CommandType::kBuildHomes,
                        500, 2});
        active.enqueue({t1, sim::CommandType::kAddJobs,
                        300, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddFoodCapacity,
                        500, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddHealthCapacity,
                        500, 2});
        active.enqueue(
            {t1, sim::CommandType::kAddEducationCapacity,
             500, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddLeisureCapacity,
                        500, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddSafetyCapacity,
                        500, 2});
        active.enqueue(
            {t1, sim::CommandType::kAddTransportCapacity,
             500, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddGreenCapacity,
                        500, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddPowerCapacity,
                        500, 2});
        active.enqueue({t1,
                        sim::CommandType::kAddWaterCapacity,
                        500, 2});
        active.tick();
        std::printf(
            "shell-start active gate_treasury=%lld "
            "after=%lld queued=%lld\n",
            static_cast<long long>(gate_treasury),
            static_cast<long long>(active.treasury()),
            static_cast<long long>(active.queued_units()));
        assert(active.treasury() ==
               gate_treasury - 50000 - 169000);
        assert(active.treasury() > 150000);
        // Slice 6s probe: twelve months after the full
        // (6r) seed, D2's four formerly-missing services
        // must be delivered (needs > 0) and utility
        // must clear the old 448 cap from slice 6p.
        for (int i = 0; i < 12 * 3600; ++i) active.tick();
        {
          const auto sums = sim::district_summaries(
              active.cohorts(), active.districts(),
              sim::deficit_austerity_milli(
                  active.treasury()),
              &active.construction_queue());
          for (const auto& d : sums)
            std::printf(
                "seed-full d%lld res=%lld util=%lld "
                "needs le=%lld sa=%lld tr=%lld en=%lld\n",
                (long long)d.district,
                (long long)d.residents,
                (long long)d.utility_milli,
                (long long)d.needs.leisure,
                (long long)d.needs.safety,
                (long long)d.needs.transport,
                (long long)d.needs.environment);
          assert(sums.size() == 3);
          assert(sums[2].residents > 0);
          assert(sums[2].needs.leisure > 0 &&
                 sums[2].needs.safety > 0 &&
                 sums[2].needs.transport > 0 &&
                 sums[2].needs.environment > 0);
          // Exact host value 621 (588 before slice 7c goods
          // recalibration, 523 before slice 6z
          // occupancy housing): above the 6p cap but
          // still below the 600 objective floor, so
          // full seeding is necessary, not sufficient
          // -- service density/staffing must still
          // grow with population.
          assert(sums[2].utility_milli == 621);
        }
        // Slice 6t probe: one more seed-sized service
        // round in D2 (all seven +500, no homes/jobs),
        // twelve more months: does utility reach the
        // 600 floor, and at what treasury cost?
        {
          const int64_t before = active.treasury();
          const int64_t t = static_cast<int64_t>(
                                active.tick_count()) +
                            1;
          for (auto type :
               {sim::CommandType::kAddFoodCapacity,
                sim::CommandType::kAddHealthCapacity,
                sim::CommandType::kAddEducationCapacity,
                sim::CommandType::kAddLeisureCapacity,
                sim::CommandType::kAddSafetyCapacity,
                sim::CommandType::kAddTransportCapacity,
                sim::CommandType::kAddGreenCapacity})
            active.enqueue({t, type, 500, 2});
          active.tick();
          std::printf(
              "seed-full round cost=%lld treasury=%lld\n",
              (long long)(before - active.treasury()),
              (long long)active.treasury());
          for (int i = 0; i < 12 * 3600 - 1; ++i)
            active.tick();
          const auto sums = sim::district_summaries(
              active.cohorts(), active.districts(),
              sim::deficit_austerity_milli(
                  active.treasury()),
              &active.construction_queue());
          for (const auto& d : sums)
            std::printf(
                "seed-full2 d%lld res=%lld util=%lld\n",
                (long long)d.district,
                (long long)d.residents,
                (long long)d.utility_milli);
          assert(sums[2].residents == 1022);
          // Exact (slice 6z re-baseline): the extra
          // round lifts D2 past the 600 floor (757,
          // was 669) while the founding pair dilutes
          // to 560/598 -- utility is a per-district
          // treadmill, not a one-time fix.
          assert(sums[2].utility_milli == 751);
          // Slice 6u probe: objective 3 reads resident-
          // weighted citywide utility (sim.cpp/android
          // shell), not the best district. D2 at 669
          // must not mask the founding pair ~500.
          int64_t wsum = 0, rsum = 0, umin = 1000;
          for (const auto& d : sums) {
            wsum += d.utility_milli * d.residents;
            rsum += d.residents;
            if (d.residents > 0 &&
                d.utility_milli < umin)
              umin = d.utility_milli;
          }
          const int64_t city_util =
              rsum > 0 ? wsum / rsum : 0;
          std::printf(
              "seed-full2 city_util=%lld min_util=%lld "
              "pop=%lld\n",
              (long long)city_util, (long long)umin,
              (long long)rsum);
          assert(city_util == 631);
          assert(umin == 560);
          assert(rsum == 2894);
          assert(umin < city_util);
          assert(city_util < sums[2].utility_milli);
        }
        // Slice 6v probe: rotate the service round to
        // the founding pair (+500 all seven in D0 and
        // D1), twelve more months: does citywide
        // utility clear 600, or does D2 dilute below
        // while they recover (whack-a-mole)?
        {
          const int64_t before = active.treasury();
          const int64_t t = static_cast<int64_t>(
                                active.tick_count()) +
                            1;
          for (int64_t d : {0, 1})
            for (auto type :
                 {sim::CommandType::kAddFoodCapacity,
                  sim::CommandType::
                      kAddHealthCapacity,
                  sim::CommandType::
                      kAddEducationCapacity,
                  sim::CommandType::
                      kAddLeisureCapacity,
                  sim::CommandType::
                      kAddSafetyCapacity,
                  sim::CommandType::
                      kAddTransportCapacity,
                  sim::CommandType::
                      kAddGreenCapacity})
              active.enqueue({t, type, 500,
                              static_cast<int32_t>(d)});
          active.tick();
          std::printf(
              "seed-full3 round cost=%lld "
              "treasury=%lld\n",
              (long long)(before - active.treasury()),
              (long long)active.treasury());
          for (int i = 0; i < 12 * 3600 - 1; ++i)
            active.tick();
          const auto sums = sim::district_summaries(
              active.cohorts(), active.districts(),
              sim::deficit_austerity_milli(
                  active.treasury()),
              &active.construction_queue());
          int64_t wsum = 0, rsum = 0;
          for (const auto& d : sums) {
            std::printf(
                "seed-full3 d%lld res=%lld "
                "util=%lld\n",
                (long long)d.district,
                (long long)d.residents,
                (long long)d.utility_milli);
            wsum += d.utility_milli * d.residents;
            rsum += d.residents;
          }
          std::printf(
              "seed-full3 city_util=%lld pop=%lld "
              "treasury=%lld\n",
              (long long)(rsum > 0 ? wsum / rsum : 0),
              (long long)rsum,
              (long long)active.treasury());
          // Exact (slice 6z re-baseline): rotating
          // rounds lift citywide 633 -> 653, every
          // district >= 600 (602/794/685 at pop
          // 3214); D0 (1737 residents) still gains
          // least from the same +500 round that
          // takes D1 (393) to 794 -- rounds must
          // scale with district size.
          assert(rsum == 3223);
          assert(wsum / rsum == 651);
          assert(sums[0].utility_milli == 601);
          assert(sums[1].utility_milli == 794);
          assert(sums[2].utility_milli == 681);
        }
        // Slice 6w probe: a double round (+1000 all
        // seven) in D0 alone, twelve months: does
        // size-scaled service clear citywide 600?
        {
          const int64_t before = active.treasury();
          const int64_t t = static_cast<int64_t>(
                                active.tick_count()) +
                            1;
          for (auto type :
               {sim::CommandType::kAddFoodCapacity,
                sim::CommandType::kAddHealthCapacity,
                sim::CommandType::
                    kAddEducationCapacity,
                sim::CommandType::kAddLeisureCapacity,
                sim::CommandType::kAddSafetyCapacity,
                sim::CommandType::
                    kAddTransportCapacity,
                sim::CommandType::kAddGreenCapacity})
            active.enqueue({t, type, 1000, 0});
          active.tick();
          std::printf(
              "seed-full4 round cost=%lld "
              "treasury=%lld\n",
              (long long)(before - active.treasury()),
              (long long)active.treasury());
          for (int i = 0; i < 12 * 3600 - 1; ++i)
            active.tick();
          const auto sums = sim::district_summaries(
              active.cohorts(), active.districts(),
              sim::deficit_austerity_milli(
                  active.treasury()),
              &active.construction_queue());
          int64_t wsum = 0, rsum = 0;
          for (const auto& d : sums) {
            std::printf(
                "seed-full4 d%lld res=%lld "
                "util=%lld\n",
                (long long)d.district,
                (long long)d.residents,
                (long long)d.utility_milli);
            wsum += d.utility_milli * d.residents;
            rsum += d.residents;
          }
          std::printf(
              "seed-full4 city_util=%lld pop=%lld "
              "treasury=%lld\n",
              (long long)(rsum > 0 ? wsum / rsum : 0),
              (long long)rsum,
              (long long)active.treasury());
          // Exact (slice 6z re-baseline): size-scaled
          // round clears the floor everywhere
          // (655/681/660, citywide 659 at pop 3455).
          // Objective 3's utility leg is reachable
          // at ~3.5k pop with rotating size-scaled
          // service rounds; treasury still grows
          // (3.10M) -- money never binds.
          assert(rsum == 3458);
          assert(wsum / rsum == 659);
          for (const auto& d : sums)
            assert(d.utility_milli >= 600);
        }
        auto grown = active;
        // Slice 6x probe: from the 6w state (pop 3455,
        // citywide utility 659) can objective 2's
        // 5000-pop leg be reached while holding
        // utility >= 600? Leg A idle 24 months;
        // prints decide the exact asserts.
        for (int leg = 0; leg < 4; ++leg) {
          for (int i = 0; i < 6 * 3600; ++i)
            active.tick();
          const auto sums = sim::district_summaries(
              active.cohorts(), active.districts(),
              sim::deficit_austerity_milli(
                  active.treasury()),
              &active.construction_queue());
          int64_t wsum = 0, rsum = 0;
          for (const auto& d : sums) {
            std::printf(
                "seed-full5 m+%d d%lld res=%lld "
                "util=%lld\n",
                (leg + 1) * 6,
                (long long)d.district,
                (long long)d.residents,
                (long long)d.utility_milli);
            wsum += d.utility_milli * d.residents;
            rsum += d.residents;
          }
          std::printf(
              "seed-full5 m+%d city_util=%lld pop=%lld "
              "treasury=%lld\n",
              (leg + 1) * 6,
              (long long)(rsum > 0 ? wsum / rsum : 0),
              (long long)rsum,
              (long long)active.treasury());
          assert(rsum > 0);
          if (leg == 3) {
            // Exact idle decay (slice 6z re-baseline):
            // utility 659 -> 544 and pop shrinks
            // 3455 -> 3265 in 24 months (condition
            // decay + dilution); standing still loses
            // objective 3's floor.
            assert(rsum == 3264);
            assert(wsum / rsum == 544);
          }
        }
        // Slice 6y probe: same 6w state, active leg:
        // homes+jobs+services round now, service
        // round again at +12 months. Reach pop 5000
        // holding citywide utility >= 600?
        {
          auto build_round = [&](int64_t homes0,
                                 int64_t jobs0,
                                 int64_t svc0,
                                 int64_t homes2,
                                 int64_t jobs2,
                                 int64_t svc2) {
            const int64_t t = static_cast<int64_t>(
                                  grown.tick_count()) +
                              1;
            if (homes0 > 0)
              grown.enqueue({t,
                             sim::CommandType::
                                 kBuildHomes,
                             homes0, 0});
            if (jobs0 > 0)
              grown.enqueue({t,
                             sim::CommandType::kAddJobs,
                             jobs0, 0});
            if (homes2 > 0)
              grown.enqueue({t,
                             sim::CommandType::
                                 kBuildHomes,
                             homes2, 2});
            if (jobs2 > 0)
              grown.enqueue({t,
                             sim::CommandType::kAddJobs,
                             jobs2, 2});
            for (auto type :
                 {sim::CommandType::kAddFoodCapacity,
                  sim::CommandType::kAddHealthCapacity,
                  sim::CommandType::
                      kAddEducationCapacity,
                  sim::CommandType::
                      kAddLeisureCapacity,
                  sim::CommandType::kAddSafetyCapacity,
                  sim::CommandType::
                      kAddTransportCapacity,
                  sim::CommandType::kAddGreenCapacity}) {
              if (svc0 > 0)
                grown.enqueue({t, type, svc0, 0});
              if (svc2 > 0)
                grown.enqueue({t, type, svc2, 2});
            }
            grown.tick();
          };
          build_round(1500, 900, 1000, 1000, 600, 500);
          for (int leg = 0; leg < 4; ++leg) {
            for (int i = 0; i < 6 * 3600 - 1; ++i)
              grown.tick();
            const auto sums = sim::district_summaries(
                grown.cohorts(), grown.districts(),
                sim::deficit_austerity_milli(
                    grown.treasury()),
                &grown.construction_queue());
            int64_t wsum = 0, rsum = 0;
            for (const auto& d : sums) {
              std::printf(
                  "seed-grow m+%d d%lld res=%lld "
                  "util=%lld needs h=%lld/%lld/%lld/%lld"
                  "/%lld/%lld/%lld/%lld emp=%lld\n",
                  (leg + 1) * 6,
                  (long long)d.district,
                  (long long)d.residents,
                  (long long)d.utility_milli,
                  (long long)d.needs.housing,
                  (long long)d.needs.food,
                  (long long)d.needs.health,
                  (long long)d.needs.education,
                  (long long)d.needs.leisure,
                  (long long)d.needs.safety,
                  (long long)d.needs.transport,
                  (long long)d.needs.environment,
                  (long long)d.employed);
              wsum += d.utility_milli * d.residents;
              rsum += d.residents;
            }
            std::printf(
                "seed-grow m+%d city_util=%lld pop=%lld "
                "treasury=%lld\n",
                (leg + 1) * 6,
                (long long)(rsum > 0 ? wsum / rsum : 0),
                (long long)rsum,
                (long long)grown.treasury());
            assert(rsum > 0);
            if (leg == 3) {
              // Exact (slice 6z re-baseline): pop leg
              // clears 5000 (5836) but citywide utility
              // still falls to 482 (was 429 under
              // vacant-share housing). Occupancy housing
              // now reads 395-547 -- the utility gate
              // (power/water coverage as homes grow)
              // scales it down -- and food stays
              // goods-capped (210-292), so utility
              // >=600 at objective 3's 10000 pop needs
              // the food/goods and utility-capacity
              // legs fixed next, not housing.
              assert(rsum == 5886);
              assert(wsum / rsum == 479);
              assert(sums[0].needs.housing < 600);
              assert(sums[0].needs.food < 350);
            }
            if (leg == 1)
              build_round(0, 0, 1000, 0, 0, 500);
          }
        }
        // Slice 7a probe: decompose the 6y food cap.
        // Food = coverage(capacity/residents) halved by
        // goods shortage; goods balance needs employed
        // >= 50% of residents (2000 milli/worker vs
        // 1000/resident). Which leg binds at 5836 pop:
        // food capacity, jobs/participation, or stock?
        {
          const auto sums = sim::district_summaries(
              grown.cohorts(), grown.districts(),
              sim::deficit_austerity_milli(
                  grown.treasury()),
              &grown.construction_queue());
          const auto& dt = grown.districts();
          for (size_t i = 0; i < sums.size(); ++i) {
            const auto& d = sums[i];
            std::printf(
                "seed-food d%lld res=%lld emp=%lld "
                "elig=%lld jobs=%lld foodcap=%lld "
                "stock=%lld shortage=%lld power=%lld "
                "water=%lld homes=%lld utilfac=%lld "
                "foodneed=%lld\n",
                (long long)d.district,
                (long long)d.residents,
                (long long)d.employed,
                (long long)d.eligible_workers,
                (long long)d.jobs,
                (long long)dt.food_capacity[i],
                (long long)dt.goods_stock[i],
                (long long)sim::goods_cover_shortage_milli(
                    dt.goods_stock[i], d.residents),
                (long long)d.power_capacity,
                (long long)d.water_capacity,
                (long long)d.homes,
                (long long)d.utility_factor_milli,
                (long long)d.needs.food);
            assert(d.residents > 0);
            // Exact (slice 7a): jobs bind in every
            // district (employed == jobs << eligible),
            // goods stock is 0, shortage 1000 -- food
            // is halved by jobs starvation, and power/
            // water lag homes in D0/D2.
            assert(d.employed == d.jobs);
            assert(dt.goods_stock[i] == 0);
          }
          assert(sums[0].employed * 1000 /
                     sums[0].residents <
                 250);
          assert(sums[0].utility_factor_milli == 452);
          assert(sums[2].utility_factor_milli == 208);
        }
        // Slice 7b probe: is the 6y utility collapse
        // a build-mix error the player can fix? One
        // size-scaled round from the 6y state: jobs to
        // ~55% of residents, power/water to homes,
        // +1000/+500 all services in D0/D2. Twelve
        // months: does citywide utility recover >=600
        // at ~6k pop (objective 3 leg at 10k)?
        {
          auto fed = grown;
          const int64_t t = static_cast<int64_t>(
                                fed.tick_count()) +
                            1;
          auto enq = [&](sim::CommandType type,
                         int64_t amount, int32_t d) {
            fed.enqueue({t, type, amount, d});
          };
          enq(sim::CommandType::kAddJobs, 1100, 0);
          enq(sim::CommandType::kAddJobs, 500, 2);
          enq(sim::CommandType::kAddJobs, 150, 1);
          for (int32_t d : {0, 2}) {
            const int64_t amt = d == 0 ? 1000 : 500;
            enq(sim::CommandType::kAddPowerCapacity,
                amt, d);
            enq(sim::CommandType::kAddWaterCapacity,
                amt, d);
            for (auto type :
                 {sim::CommandType::kAddFoodCapacity,
                  sim::CommandType::kAddHealthCapacity,
                  sim::CommandType::
                      kAddEducationCapacity,
                  sim::CommandType::kAddLeisureCapacity,
                  sim::CommandType::kAddSafetyCapacity,
                  sim::CommandType::
                      kAddTransportCapacity,
                  sim::CommandType::kAddGreenCapacity})
              enq(type, amt, d);
          }
          fed.tick();
          for (int leg = 0; leg < 2; ++leg) {
            for (int i = 0; i < 6 * 3600 - 1; ++i)
              fed.tick();
            const auto sums = sim::district_summaries(
                fed.cohorts(), fed.districts(),
                sim::deficit_austerity_milli(
                    fed.treasury()),
                &fed.construction_queue());
            int64_t wsum = 0, rsum = 0;
            for (const auto& d : sums) {
              std::printf(
                  "seed-fed m+%d d%lld res=%lld "
                  "util=%lld food=%lld housing=%lld "
                  "emp=%lld power=%lld water=%lld\n",
                  (leg + 1) * 6,
                  (long long)d.district,
                  (long long)d.residents,
                  (long long)d.utility_milli,
                  (long long)d.needs.food,
                  (long long)d.needs.housing,
                  (long long)d.employed,
                  (long long)d.power_milli,
                  (long long)d.water_milli);
              wsum += d.utility_milli * d.residents;
              rsum += d.residents;
            }
            std::printf(
                "seed-fed m+%d city_util=%lld pop=%lld "
                "treasury=%lld\n",
                (leg + 1) * 6,
                (long long)(rsum > 0 ? wsum / rsum : 0),
                (long long)rsum,
                (long long)fed.treasury());
            assert(rsum > 0);
            // Exact (slice 7b, with 7c goods output
            // 2400): size-scaled jobs/power/services
            // lift citywide 479 -> 577 at pop 6348 in
            // 6 months, then condition/age decay pulls
            // it to 532 -- still below 600, so the
            // remaining legs are D2 housing (power/
            // water vs homes), D1 services, and
            // maintenance, not food alone.
            if (leg == 0) {
              assert(rsum == 6348);
              assert(wsum / rsum == 577);
            } else {
              assert(rsum == 6506);
              assert(wsum / rsum == 532);
            }
          }
        }
        // Slice 7e probe: 7b round + utilities sized to
        // demand. D2 power/water coverage was 344 (cap
        // 1000 vs homes+jobs ~2900 after zoning growth);
        // add +2000 power/water in D2 and +500 in D0/D1
        // on top of the 7b round. Does citywide utility
        // clear 600 at m+6, and what survives to m+12?
        {
          auto fed = grown;
          const int64_t t = static_cast<int64_t>(
                                fed.tick_count()) +
                            1;
          auto enq = [&](sim::CommandType type,
                         int64_t amount, int32_t d) {
            fed.enqueue({t, type, amount, d});
          };
          enq(sim::CommandType::kAddJobs, 1100, 0);
          enq(sim::CommandType::kAddJobs, 500, 2);
          enq(sim::CommandType::kAddJobs, 150, 1);
          for (int32_t d : {0, 2}) {
            const int64_t amt = d == 0 ? 1000 : 500;
            enq(sim::CommandType::kAddPowerCapacity,
                amt, d);
            enq(sim::CommandType::kAddWaterCapacity,
                amt, d);
            for (auto type :
                 {sim::CommandType::kAddFoodCapacity,
                  sim::CommandType::kAddHealthCapacity,
                  sim::CommandType::
                      kAddEducationCapacity,
                  sim::CommandType::kAddLeisureCapacity,
                  sim::CommandType::kAddSafetyCapacity,
                  sim::CommandType::
                      kAddTransportCapacity,
                  sim::CommandType::kAddGreenCapacity})
              enq(type, amt, d);
          }
          enq(sim::CommandType::kAddPowerCapacity, 2000, 2);
          enq(sim::CommandType::kAddWaterCapacity, 2000, 2);
          enq(sim::CommandType::kAddPowerCapacity, 500, 0);
          enq(sim::CommandType::kAddWaterCapacity, 500, 0);
          enq(sim::CommandType::kAddPowerCapacity, 500, 1);
          enq(sim::CommandType::kAddWaterCapacity, 500, 1);
          fed.tick();
          for (int leg = 0; leg < 2; ++leg) {
            for (int i = 0; i < 6 * 3600 - 1; ++i)
              fed.tick();
            const auto sums = sim::district_summaries(
                fed.cohorts(), fed.districts(),
                sim::deficit_austerity_milli(
                    fed.treasury()),
                &fed.construction_queue());
            int64_t wsum = 0, rsum = 0;
            for (const auto& d : sums) {
              std::printf(
                  "seed-fed-util m+%d d%lld res=%lld "
                  "util=%lld housing=%lld power=%lld\n",
                  (leg + 1) * 6,
                  (long long)d.district,
                  (long long)d.residents,
                  (long long)d.utility_milli,
                  (long long)d.needs.housing,
                  (long long)d.power_milli);
              wsum += d.utility_milli * d.residents;
              rsum += d.residents;
            }
            std::printf(
                "seed-fed-util m+%d city_util=%lld "
                "pop=%lld treasury=%lld\n",
                (leg + 1) * 6,
                (long long)(rsum > 0 ? wsum / rsum : 0),
                (long long)rsum,
                (long long)fed.treasury());
            assert(rsum > 0);
            // Exact (slice 7e): utilities sized to
            // demand clear objective 3's utility floor
            // at m+6 (633, pop 6476; D2 housing
            // 473 -> 918 at full coverage), then
            // condition/age decay pulls it to 588 by
            // m+12 -- maintenance is the remaining leg,
            // not capacity.
            if (leg == 0) {
              assert(rsum == 6476);
              assert(wsum / rsum == 633);
              // Slice 7f: maintenance twin. Clone the
              // m+6 state, fully maintain every service
              // in every district once (budget 100000
              // each, far above restore cost), run the
              // same 6 months as the control leg.
              auto kept = fed;
              const int64_t kt = static_cast<int64_t>(
                                     kept.tick_count()) +
                                 1;
              const int64_t treasury_before =
                  kept.treasury();
              for (int32_t d : {0, 1, 2})
                for (const auto& c :
                     sim::maintain_service_commands(
                         d, 100000, kt))
                  kept.enqueue(c);
              kept.tick();
              const int64_t spent =
                  treasury_before - kept.treasury();
              for (int i = 0; i < 6 * 3600 - 1; ++i)
                kept.tick();
              const auto ksums = sim::district_summaries(
                  kept.cohorts(), kept.districts(),
                  sim::deficit_austerity_milli(
                      kept.treasury()),
                  &kept.construction_queue());
              int64_t kw = 0, kr = 0;
              for (const auto& d : ksums) {
                kw += d.utility_milli * d.residents;
                kr += d.residents;
              }
              std::printf(
                  "seed-fed-maint m+12 city_util=%lld "
                  "pop=%lld spent=%lld treasury=%lld\n",
                  (long long)(kr > 0 ? kw / kr : 0),
                  (long long)kr, (long long)spent,
                  (long long)kept.treasury());
              assert(kr > 0);
              // Exact (slice 7f): one full maintenance
              // round at m+6 holds utility at 699 by
              // m+12 (control 588) and pop grows to
              // 7008; treasury delta across the
              // maintenance tick is 22082 -- condition
              // is the decisive, cheap leg. Objective 3
              // utility is reachable with capacity +
              // periodic maintenance.
              assert(kr == 7008);
              assert(kw / kr == 699);
              assert(spent == 22082);
              // Slice 7h probe: objective-3 full run.
              // From the 7f kept state (pop 7008, util
              // 699), repeat 6-month cycles of full
              // maintenance + a growth round (homes/
              // jobs/power/water/services +500 in D0/D2,
              // +250 in D1). Does pop reach 10000 with
              // utility >= 600 sustained?
              auto scaled = kept;  // slice 7i twin
              auto scaled8 = kept;  // slice 7k twin
              auto paced = kept;  // slice 7l twin
              auto housed = kept;  // slice 7o twin
              for (int cycle = 0; cycle < 6; ++cycle) {
                const int64_t ct = static_cast<int64_t>(
                                       kept.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    kept.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t amt = d == 1 ? 250 : 500;
                  kept.enqueue({ct, sim::CommandType::
                                        kBuildHomes,
                                amt, d});
                  kept.enqueue({ct, sim::CommandType::
                                        kAddJobs,
                                amt, d});
                  kept.enqueue({ct, sim::CommandType::
                                        kAddPowerCapacity,
                                amt, d});
                  kept.enqueue({ct, sim::CommandType::
                                        kAddWaterCapacity,
                                amt, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    kept.enqueue({ct, type, amt, d});
                }
                kept.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  kept.tick();
                const auto csums = sim::district_summaries(
                    kept.cohorts(), kept.districts(),
                    sim::deficit_austerity_milli(
                        kept.treasury()),
                    &kept.construction_queue());
                int64_t cw = 0, cr = 0;
                for (const auto& d : csums) {
                  cw += d.utility_milli * d.residents;
                  cr += d.residents;
                }
                std::printf(
                    "seed-obj3 cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld\n",
                    cycle, (long long)cr,
                    (long long)(cr > 0 ? cw / cr : 0),
                    (long long)kept.treasury());
                assert(cr > 0);
                // Exact (slice 7h): objective 3 (pop
                // 10000 + utility 600) first clears at
                // cycle 2 (11517 / 639) and holds
                // through cycle 4 (14401 / 601) under
                // 6-month maintenance + growth rounds;
                // cycle 5 decays to 588 -- rounds must
                // scale with city size, not stay fixed.
                static const int64_t kObj3Pop[6] = {
                    8326, 9933, 11517, 13006, 14401,
                    15715};
                static const int64_t kObj3Util[6] = {
                    701, 668, 639, 617, 601, 588};
                assert(cr == kObj3Pop[cycle]);
                assert(cw / cr == kObj3Util[cycle]);
                if (cycle == 2)
                  assert(sim::evaluate_objectives(
                             cr, kept.treasury(),
                             cw / cr)
                             .completed >= 3);
              }
              // Slice 7i probe: size-scaled rounds.
              // Same cycles, but round size scales with
              // population (pop/12 in D0/D2, pop/24 in
              // D1, recomputed each cycle) instead of
              // fixed 500/250. Does utility hold >=600
              // past cycle 5 where fixed rounds decay?
              // Slice 7j: extend to 12 cycles toward
              // objective 4 (50000 pop + utility 600,
              // the vertical-slice city).
              for (int cycle = 0; cycle < 12; ++cycle) {
                const int64_t pop_now = scaled.population();
                const int64_t ct = static_cast<int64_t>(
                                       scaled.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    scaled.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t amt =
                      d == 1 ? pop_now / 24 : pop_now / 12;
                  scaled.enqueue({ct, sim::CommandType::
                                          kBuildHomes,
                                  amt, d});
                  scaled.enqueue({ct, sim::CommandType::
                                          kAddJobs,
                                  amt, d});
                  scaled.enqueue({ct, sim::CommandType::
                                          kAddPowerCapacity,
                                  amt, d});
                  scaled.enqueue({ct, sim::CommandType::
                                          kAddWaterCapacity,
                                  amt, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    scaled.enqueue({ct, type, amt, d});
                }
                scaled.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  scaled.tick();
                const auto ssums = sim::district_summaries(
                    scaled.cohorts(), scaled.districts(),
                    sim::deficit_austerity_milli(
                        scaled.treasury()),
                    &scaled.construction_queue());
                int64_t sw = 0, sr = 0;
                for (const auto& d : ssums) {
                  sw += d.utility_milli * d.residents;
                  sr += d.residents;
                }
                std::printf(
                    "seed-obj3-scaled cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld\n",
                    cycle, (long long)sr,
                    (long long)(sr > 0 ? sw / sr : 0),
                    (long long)scaled.treasury());
                assert(sr > 0);
                // Exact (slice 7i): scaled rounds hold
                // utility >=600 through cycle 4 at pop
                // 21460 (fixed rounds: 14401/601) and
                // clear objective 3 a cycle earlier in
                // pop terms (10810/672 at cycle 1);
                // cycle 5 still decays to 597 at 26801
                // -- pop/12 scaling is close but slight
                // under-provisioning compounds.
                static const int64_t kScaledPop[6] = {
                    8552, 10810, 13638, 17134, 21460,
                    26801};
                static const int64_t kScaledUtil[6] = {
                    703, 672, 645, 624, 609, 597};
                if (cycle < 6) {
                  assert(sr == kScaledPop[cycle]);
                  assert(sw / sr == kScaledUtil[cycle]);
                } else {
                  // Exact (slice 7j): objective-4 pop
                  // leg (50000) clears at cycle 8
                  // (51819) but utility 576 < 600 and
                  // keeps decaying to 565 at pop 99638
                  // -- pop/12 rounds under-provision
                  // services/utilities at scale; the
                  // vertical-slice gate needs a larger
                  // round fraction or per-need sizing.
                  static const int64_t kObj4Pop[6] = {
                      33418, 41627, 51819, 64466,
                      80143, 99638};
                  static const int64_t kObj4Util[6] = {
                      588, 581, 576, 571, 568, 565};
                  assert(sr == kObj4Pop[cycle - 6]);
                  assert(sw / sr == kObj4Util[cycle - 6]);
                }
              }
              // Slice 7k probe: larger round fraction.
              // pop/12 under-provisions at objective-4
              // scale (7j utility 576 at 51819). Twin
              // with pop/8 rounds (pop/16 in D1), same
              // 12 maintenance+growth cycles: does
              // utility hold >=600 past 50000 pop, and
              // what does the bigger round cost the
              // treasury?
              for (int cycle = 0; cycle < 12; ++cycle) {
                const int64_t pop_now = scaled8.population();
                const int64_t ct = static_cast<int64_t>(
                                       scaled8.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    scaled8.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t amt =
                      d == 1 ? pop_now / 16 : pop_now / 8;
                  scaled8.enqueue({ct, sim::CommandType::
                                           kBuildHomes,
                                   amt, d});
                  scaled8.enqueue({ct, sim::CommandType::
                                           kAddJobs,
                                   amt, d});
                  scaled8.enqueue({ct, sim::CommandType::
                                           kAddPowerCapacity,
                                   amt, d});
                  scaled8.enqueue({ct, sim::CommandType::
                                           kAddWaterCapacity,
                                   amt, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    scaled8.enqueue({ct, type, amt, d});
                }
                scaled8.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  scaled8.tick();
                const auto esums = sim::district_summaries(
                    scaled8.cohorts(), scaled8.districts(),
                    sim::deficit_austerity_milli(
                        scaled8.treasury()),
                    &scaled8.construction_queue());
                int64_t ew = 0, er = 0;
                for (const auto& d : esums) {
                  ew += d.utility_milli * d.residents;
                  er += d.residents;
                }
                std::printf(
                    "seed-obj4-scaled8 cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld\n",
                    cycle, (long long)er,
                    (long long)(er > 0 ? ew / er : 0),
                    (long long)scaled8.treasury());
                assert(er > 0);
                // Exact (slice 7k): pop/8 rounds grow
                // far faster (344668 by cycle 11) but
                // utility still slips under 600 at
                // cycle 5 (49427 / 599) and asymptotes
                // ~579 -- bigger uniform rounds feed
                // growth that dilutes delivered
                // coverage; round size alone cannot
                // hold the objective-4 utility leg.
                // Treasury is never the constraint
                // (386M by cycle 11). Next: per-need
                // sizing (pace homes/jobs, oversize
                // services/utilities).
                static const int64_t kScaled8Pop[12] = {
                    9377, 13160, 18431, 25666, 35659,
                    49427, 68393, 94592, 130730, 180624,
                    249518, 344668};
                static const int64_t kScaled8Util[12] = {
                    706, 667, 639, 621, 608, 599,
                    592, 587, 584, 582, 580, 579};
                assert(er == kScaled8Pop[cycle]);
                assert(ew / er == kScaled8Util[cycle]);
              }
              // Slice 7l probe: per-need sizing. Uniform
              // rounds (7i pop/12, 7k pop/8) both decay
              // under 600 because homes feed growth that
              // dilutes coverage. Pace homes/jobs at
              // pop/16 (pop/32 in D1) and oversize
              // power/water/services at pop/6 (pop/12
              // in D1): does utility hold >=600 past
              // objective-4 pop 50000?
              for (int cycle = 0; cycle < 12; ++cycle) {
                const int64_t pop_now = paced.population();
                const int64_t ct = static_cast<int64_t>(
                                       paced.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    paced.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  paced.enqueue({ct, sim::CommandType::
                                         kBuildHomes,
                                 grow, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddJobs,
                                 grow, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddPowerCapacity,
                                 serve, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddWaterCapacity,
                                 serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    paced.enqueue({ct, type, serve, d});
                }
                paced.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  paced.tick();
                const auto psums = sim::district_summaries(
                    paced.cohorts(), paced.districts(),
                    sim::deficit_austerity_milli(
                        paced.treasury()),
                    &paced.construction_queue());
                int64_t pw = 0, pr = 0;
                for (const auto& d : psums) {
                  pw += d.utility_milli * d.residents;
                  pr += d.residents;
                }
                std::printf(
                    "seed-obj4-paced cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld\n",
                    cycle, (long long)pr,
                    (long long)(pr > 0 ? pw / pr : 0),
                    (long long)paced.treasury());
                assert(pr > 0);
                // Exact (slice 7l): per-need sizing
                // holds utility far above the floor --
                // objective 4 (50000 pop + utility
                // 600) clears at cycle 9 (55940 / 924)
                // and utility keeps rising to 928 at
                // pop 83271, vs uniform pop/8 decaying
                // to 579 (7k). Services oversized at
                // pop/6 saturate needs ~960-985;
                // housing (~800, occupancy) and
                // environment (~850) are the weakest
                // delivered needs at cycle 11. The
                // vertical-slice utility leg is a
                // pacing/sizing lesson, not a formula
                // ceiling.
                static const int64_t kPacedPop[12] = {
                    8494, 10641, 13265, 16456, 20310,
                    24968, 30623, 37481, 45811, 55940,
                    68261, 83271};
                static const int64_t kPacedUtil[12] = {
                    819, 866, 885, 892, 899, 905,
                    911, 916, 921, 924, 927, 928};
                assert(pr == kPacedPop[cycle]);
                assert(pw / pr == kPacedUtil[cycle]);
                if (cycle == 9)
                  assert(sim::evaluate_objectives(
                             pr, paced.treasury(),
                             pw / pr)
                             .completed >= 4);
                if (cycle == 11)
                  for (const auto& d : psums)
                    std::printf(
                        "seed-obj4-paced d%d res=%lld "
                        "util=%lld needs h=%lld f=%lld "
                        "he=%lld ed=%lld le=%lld sa=%lld "
                        "tr=%lld en=%lld power=%lld "
                        "water=%lld shortage=%lld\n",
                        d.district,
                        (long long)d.residents,
                        (long long)d.utility_milli,
                        (long long)d.needs.housing,
                        (long long)d.needs.food,
                        (long long)d.needs.health,
                        (long long)d.needs.education,
                        (long long)d.needs.leisure,
                        (long long)d.needs.safety,
                        (long long)d.needs.transport,
                        (long long)d.needs.environment,
                        (long long)d.power_milli,
                        (long long)d.water_milli,
                        (long long)
                            d.goods_shortage_milli);
              }
              // Slice 7n probe: objective-5 extension.
              // Continue the paced policy six more
              // cycles from cycle 11 (83271 / 928):
              // objective 5 is 100000 pop at utility
              // >=650 -- does per-need sizing hold
              // utility as the city crosses 100k, the
              // first scale where the master plan's
              // chunk/sector hierarchy matters?
              for (int cycle = 12; cycle < 18; ++cycle) {
                const int64_t pop_now = paced.population();
                const int64_t ct = static_cast<int64_t>(
                                       paced.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    paced.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  paced.enqueue({ct, sim::CommandType::
                                         kBuildHomes,
                                 grow, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddJobs,
                                 grow, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddPowerCapacity,
                                 serve, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddWaterCapacity,
                                 serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    paced.enqueue({ct, type, serve, d});
                }
                paced.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  paced.tick();
                const auto qsums = sim::district_summaries(
                    paced.cohorts(), paced.districts(),
                    sim::deficit_austerity_milli(
                        paced.treasury()),
                    &paced.construction_queue());
                int64_t qw = 0, qr = 0;
                for (const auto& d : qsums) {
                  qw += d.utility_milli * d.residents;
                  qr += d.residents;
                }
                std::printf(
                    "seed-obj5-paced cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld\n",
                    cycle, (long long)qr,
                    (long long)(qr > 0 ? qw / qr : 0),
                    (long long)paced.treasury());
                assert(qr > 0);
                // Exact (slice 7n): objective 5
                // (100000 pop + utility 650) clears at
                // cycle 12 (101518 / 930); utility
                // saturates ~931 while pop grows to
                // 272952 by cycle 17 -- per-need sizing
                // scales past 100k with no utility
                // decay; housing/environment remain
                // the binding needs, not services.
                static const int64_t kObj5Pop[6] = {
                    101518, 123755, 150837, 183814,
                    223991, 272952};
                static const int64_t kObj5Util[6] = {
                    930, 930, 931, 931, 931, 931};
                assert(qr == kObj5Pop[cycle - 12]);
                assert(qw / qr == kObj5Util[cycle - 12]);
                if (cycle == 12)
                  assert(sim::evaluate_objectives(
                             qr, paced.treasury(),
                             qw / qr)
                             .completed >= 5);
              }
              auto fooded = paced;  // slice 7s twin
              auto lean = paced;  // slice 7y twin
              auto staffed = paced;  // slice 8a twin
              auto levied = paced;  // slice 8g twin
              auto levied10 = paced;  // slice 8h twin
              // Slice 7p probe: objective-6/7 paced
              // extension. Continue the paced policy
              // seven more cycles from cycle 17
              // (272952 / 931): objective 6 is 500000
              // pop at utility >=650, objective 7 is
              // 1000000 at >=700. Does per-need sizing
              // hold utility to metropolis/megacity
              // scale in only 3 districts, and which
              // need binds at the top?
              for (int cycle = 18; cycle < 25; ++cycle) {
                const int64_t pop_now = paced.population();
                const int64_t ct = static_cast<int64_t>(
                                       paced.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    paced.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  paced.enqueue({ct, sim::CommandType::
                                         kBuildHomes,
                                 grow, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddJobs,
                                 grow, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddPowerCapacity,
                                 serve, d});
                  paced.enqueue({ct, sim::CommandType::
                                         kAddWaterCapacity,
                                 serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    paced.enqueue({ct, type, serve, d});
                }
                paced.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  paced.tick();
                const auto msums = sim::district_summaries(
                    paced.cohorts(), paced.districts(),
                    sim::deficit_austerity_milli(
                        paced.treasury()),
                    &paced.construction_queue());
                int64_t mw = 0, mr = 0;
                int64_t mh = 0, menv = 0, mfood = 0, mshort = 0;
                for (const auto& d : msums) {
                  mw += d.utility_milli * d.residents;
                  mh += d.needs.housing * d.residents;
                  menv += d.needs.environment *
                          d.residents;
                  mfood += d.needs.food * d.residents;
                  mshort += d.goods_shortage_milli *
                            d.residents;
                  mr += d.residents;
                }
                std::printf(
                    "seed-obj6-paced cycle=%d pop=%lld "
                    "city_util=%lld housing=%lld env=%lld "
                    "food=%lld shortage=%lld treasury=%lld "
                    "districts=%lld\n",
                    cycle, (long long)mr,
                    (long long)(mr > 0 ? mw / mr : 0),
                    (long long)(mr > 0 ? mh / mr : 0),
                    (long long)(mr > 0 ? menv / mr : 0),
                    (long long)(mr > 0 ? mfood / mr : 0),
                    (long long)(mr > 0 ? mshort / mr : 0),
                    (long long)paced.treasury(),
                    (long long)paced.districts().district.size());
                assert(mr > 0);
                // Exact (slice 7p): objective 6
                // (500000 + utility 650) clears at
                // cycle 21 (600997 / 927), objective 7
                // (1000000 + 700) at cycle 24
                // (1081053 / 914) -- all in 3 districts,
                // so district count never gates
                // population capacity. Utility eases
                // 931 -> 914 as food dilutes 976 -> 951
                // (goods shortage stays 0); housing
                // ~836 and environment ~864 are flat
                // ceilings (environment raw cap 875 at
                // jobs == homes, ADR 0011 pure core),
                // not scale decay.
                static const int64_t kObj6Pop[7] = {
                    332588, 405218, 493581, 600997,
                    731410, 889525, 1081053};
                static const int64_t kObj6Util[7] = {
                    931, 930, 929, 927, 924, 919, 914};
                assert(mr == kObj6Pop[cycle - 18]);
                assert(mw / mr == kObj6Util[cycle - 18]);
                // Slice 7v treasury-sink audit: exact
                // treasury per cycle. Even funding full
                // construction + maintenance every cycle,
                // surplus grows ~+214M/cycle at cycle 24
                // (~198/resident/cycle): income+property
                // tax outruns every sink at megacity
                // scale, so treasury objective legs never
                // bind late. A late-game sink (or tax
                // rebalance) is a [GT] design unit, not
                // tuned blind here.
                // Re-baselined slice 7x (admin overhead
                // 36/resident above 50000): treasury
                // 148M -> 190M, growing only ~+6M/cycle
                // at cycle 24 under full build +
                // maintenance -- the sink binds late
                // without deficit (48/resident drove
                // treasury down after cycle 15; 24 left
                // +75M/cycle surplus).
                static const int64_t kObj6Treasury[7] = {
                    148293021, 156520209, 164268872,
                    171967346, 178560877, 184519745,
                    190344785};
                assert(paced.treasury() ==
                       kObj6Treasury[cycle - 18]);
                if (cycle == 21)
                  assert(sim::evaluate_objectives(
                             mr, paced.treasury(),
                             mw / mr)
                             .completed >= 6);
                if (cycle == 24)
                  assert(sim::evaluate_objectives(
                             mr, paced.treasury(),
                             mw / mr)
                             .completed >= 7);
              }
              // Slice 7q probe: placement density at
              // megacity scale. Abstract homes/jobs
              // capacity vs the 64x64 placement cells
              // per district: if homes per district
              // dwarf 4096 cells, each placed cell
              // must read as a dense block, and new
              // districts matter for the visible grid
              // long before they matter for capacity.
              {
                const auto& dt = paced.districts();
                int64_t homes_total = 0;
                for (size_t i = 0; i < dt.homes.size();
                     ++i) {
                  std::printf(
                      "seed-obj7-density d%zu homes=%lld "
                      "jobs=%lld cells=%lld\n",
                      i, (long long)dt.homes[i],
                      (long long)dt.jobs[i],
                      (long long)sim::
                          kPlacementCellsPerDistrict);
                  homes_total += dt.homes[i];
                }
                std::printf(
                    "seed-obj7-density homes_total=%lld "
                    "homes_per_cell_x100=%lld\n",
                    (long long)homes_total,
                    (long long)(homes_total * 100 /
                                (3 * sim::
                                     kPlacementCellsPerDistrict)));
                // Exact (slice 7q): 470070 homes over
                // 3 districts = 38.25 homes per
                // placement cell on average (D2 alone
                // 309784 homes / 4096 cells). Capacity
                // is abstract and never grid-gated; a
                // placed cell must read as a dense
                // block, and founding districts is a
                // visible-grid/geography choice, not a
                // capacity requirement. Density tiers
                // per cell are a presentation/balance
                // question for final tuning [GT].
                assert(homes_total == 470070);
                assert(homes_total * 100 /
                           (3 * sim::
                                kPlacementCellsPerDistrict) ==
                       3825);
              }
              // Slice 7w probe: treasury sink sizing.
              // 7v showed surplus ~+214M/cycle at cycle
              // 24; decompose the last budget month at
              // megacity scale to size candidate sinks
              // [GT]: (a) upkeep multiplier that zeroes
              // net, (b) per-resident admin cost that
              // zeroes net, (c) revenue mix. A sink that
              // only bites at scale (admin tier above a
              // population threshold) must leave the
              // founding town untouched -- checked by
              // construction: threshold >> founding pop.
              {
                const auto& b = paced.last_budget();
                const int64_t pop = paced.population();
                const int64_t revenue = b.tax_revenue +
                    b.property_tax + b.fare_revenue;
                std::printf(
                    "seed-obj7-sink pop=%lld tax=%lld "
                    "prop=%lld fares=%lld upkeep=%lld admin=%lld "
                    "net=%lld net_per_res_x100=%lld "
                    "upkeep_mult_x100=%lld\n",
                    (long long)pop,
                    (long long)b.tax_revenue,
                    (long long)b.property_tax,
                    (long long)b.fare_revenue,
                    (long long)b.upkeep,
                    (long long)b.admin_overhead,
                    (long long)b.net,
                    (long long)(pop > 0 ? b.net * 100 / pop
                                         : 0),
                    (long long)(b.upkeep > 0
                                    ? revenue * 100 /
                                          b.upkeep
                                    : 0));
                // Exact (slices 7w+7x): revenue 70.9M
                // (tax 70.4M dominates, property levy
                // only 0.56M) vs upkeep 19.1M (3.72x);
                // pre-sink net +51.9M/month. Admin
                // overhead 37.1M leaves net +14.7M/month
                // at megacity scale.
                assert(b.applied && pop == 1081053);
                assert(b.tax_revenue == 70354650 &&
                       b.property_tax == 561741 &&
                       b.upkeep == 19050329 &&
                       b.admin_overhead == 37117908 &&
                       b.net == 14748154);
                // Slice 7z property-levy audit: levy
                // share of revenue and policy headroom.
                // At the default 1/home the levy is a
                // rounding error beside income tax;
                // even the policy cap 10/home (burden
                // 500 milli in migration utility,
                // rate/20) stays a minor lever, so
                // land-value factor widening would
                // need a rate redesign, not a tweak
                // [GT]. Shares in permille, exact.
                const int64_t share_pm =
                    b.property_tax * 1000 / revenue;
                const int64_t max_share_pm =
                    b.property_tax * 10 * 1000 /
                    (b.tax_revenue + b.property_tax * 10);
                std::printf(
                    "seed-obj7-levy share_pm=%lld "
                    "max_rate_share_pm=%lld\n",
                    (long long)share_pm,
                    (long long)max_share_pm);
                assert(share_pm == 7);
                assert(max_share_pm == 73);
              }
              // Slice 7s probe: food dilution twin.
              // 7p utility eased 931 -> 914 as food
              // diluted 976 -> 951. Twin from the same
              // cycle-17 state with food capacity at
              // serve*2 (all else paced): does food
              // hold and utility stay at the ceiling,
              // or is the easing elsewhere?
              for (int cycle = 18; cycle < 25; ++cycle) {
                const int64_t pop_now =
                    fooded.population();
                const int64_t ct = static_cast<int64_t>(
                                       fooded.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    fooded.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  fooded.enqueue({ct, sim::CommandType::
                                          kBuildHomes,
                                  grow, d});
                  fooded.enqueue({ct, sim::CommandType::
                                          kAddJobs,
                                  grow, d});
                  fooded.enqueue({ct, sim::CommandType::
                                          kAddPowerCapacity,
                                  serve, d});
                  fooded.enqueue({ct, sim::CommandType::
                                          kAddWaterCapacity,
                                  serve, d});
                  fooded.enqueue({ct, sim::CommandType::
                                          kAddFoodCapacity,
                                  serve * 2, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    fooded.enqueue({ct, type, serve, d});
                }
                fooded.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  fooded.tick();
                const auto fsums = sim::district_summaries(
                    fooded.cohorts(), fooded.districts(),
                    sim::deficit_austerity_milli(
                        fooded.treasury()),
                    &fooded.construction_queue());
                int64_t fw = 0, fr = 0, ffood = 0;
                for (const auto& d : fsums) {
                  fw += d.utility_milli * d.residents;
                  ffood += d.needs.food * d.residents;
                  fr += d.residents;
                }
                std::printf(
                    "seed-obj6-fooded cycle=%d pop=%lld "
                    "city_util=%lld food=%lld\n",
                    cycle, (long long)fr,
                    (long long)(fr > 0 ? fw / fr : 0),
                    (long long)(fr > 0 ? ffood / fr : 0));
                assert(fr > 0);
                // Exact (slice 7s): doubling food
                // capacity backfires -- food 931 <
                // paced 951 and utility 911 < 914 at
                // cycle 24. The shared staffing pool
                // (ADR 0006) dilutes across oversized
                // capacity, so delivered coverage
                // falls even as nominal capacity
                // rises. Food easing in 7p is a
                // staffing/pacing balance, not a
                // capacity shortage; paced sizing
                // stands.
                static const int64_t kFoodedPop[7] = {
                    332588, 405218, 493518, 600766,
                    730955, 888715, 1079623};
                static const int64_t kFoodedUtil[7] = {
                    931, 930, 929, 926, 922, 917, 911};
                assert(fr == kFoodedPop[cycle - 18]);
                assert(fw / fr == kFoodedUtil[cycle - 18]);
              }
              // Slice 7y probe: lean-food pacing twin.
              // 7s doubling food backfired via staffing
              // dilution; the symmetric question: food
              // at serve/2 (pop/12, D1 pop/24) from the
              // same cycle-17 state, all else paced.
              // Less nominal capacity but a fuller
              // staffing pool per unit -- does
              // delivered food hold near paced 951 and
              // utility near 914 at cycle 24, saving
              // construction/upkeep, or does capacity
              // bind?
              for (int cycle = 18; cycle < 25; ++cycle) {
                const int64_t pop_now =
                    lean.population();
                const int64_t ct = static_cast<int64_t>(
                                       lean.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    lean.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  lean.enqueue({ct, sim::CommandType::
                                        kBuildHomes,
                                grow, d});
                  lean.enqueue({ct, sim::CommandType::
                                        kAddJobs,
                                grow, d});
                  lean.enqueue({ct, sim::CommandType::
                                        kAddPowerCapacity,
                                serve, d});
                  lean.enqueue({ct, sim::CommandType::
                                        kAddWaterCapacity,
                                serve, d});
                  lean.enqueue({ct, sim::CommandType::
                                        kAddFoodCapacity,
                                serve / 2, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    lean.enqueue({ct, type, serve, d});
                }
                lean.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  lean.tick();
                const auto lsums = sim::district_summaries(
                    lean.cohorts(), lean.districts(),
                    sim::deficit_austerity_milli(
                        lean.treasury()),
                    &lean.construction_queue());
                int64_t lw = 0, lr = 0, lfood = 0;
                for (const auto& d : lsums) {
                  lw += d.utility_milli * d.residents;
                  lfood += d.needs.food * d.residents;
                  lr += d.residents;
                }
                std::printf(
                    "seed-obj6-lean cycle=%d pop=%lld "
                    "city_util=%lld food=%lld "
                    "treasury=%lld\n",
                    cycle, (long long)lr,
                    (long long)(lr > 0 ? lw / lr : 0),
                    (long long)(lr > 0 ? lfood / lr : 0),
                    (long long)lean.treasury());
                assert(lr > 0);
                // Exact (slice 7y): halving food
                // capacity binds hard -- food 660 and
                // utility 869 at cycle 24 vs paced
                // 951/914, despite treasury +26M from
                // saved build/upkeep. With 7s (double
                // food 931/911) the paced pop/6 sizing
                // sits near the staffing optimum:
                // neither direction improves utility.
                static const int64_t kLeanPop[7] = {
                    332444, 404507, 491635, 596979,
                    724127, 877706, 1063025};
                static const int64_t kLeanUtil[7] = {
                    921, 913, 903, 893, 885, 878, 869};
                assert(lr == kLeanPop[cycle - 18]);
                assert(lw / lr == kLeanUtil[cycle - 18]);
                if (cycle == 24) {
                  assert(lfood / lr == 660);
                  assert(lean.treasury() == 216834573);
                }
              }
              // Slice 8a probe: jobs-only staffing twin.
              // 7o (homes+jobs pop/12) diluted services;
              // 7s/7y bracket food capacity. Isolate the
              // staffing pool: jobs at pop/12 (D1
              // pop/24), homes/services paced, from
              // cycle 17. More eligible workers should
              // raise delivered coverage if staffing
              // binds, at upkeep/admin cost.
              for (int cycle = 18; cycle < 25; ++cycle) {
                const int64_t pop_now =
                    staffed.population();
                const int64_t ct = static_cast<int64_t>(
                                       staffed.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    staffed.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t jobs_amt =
                      d == 1 ? pop_now / 24 : pop_now / 12;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  staffed.enqueue({ct, sim::CommandType::
                                           kBuildHomes,
                                   grow, d});
                  staffed.enqueue({ct, sim::CommandType::
                                           kAddJobs,
                                   jobs_amt, d});
                  staffed.enqueue({ct, sim::CommandType::
                                           kAddPowerCapacity,
                                   serve, d});
                  staffed.enqueue({ct, sim::CommandType::
                                           kAddWaterCapacity,
                                   serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    staffed.enqueue({ct, type, serve, d});
                }
                staffed.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  staffed.tick();
                const auto ssums = sim::district_summaries(
                    staffed.cohorts(), staffed.districts(),
                    sim::deficit_austerity_milli(
                        staffed.treasury()),
                    &staffed.construction_queue());
                int64_t sw = 0, sr = 0, sfood = 0;
                for (const auto& d : ssums) {
                  sw += d.utility_milli * d.residents;
                  sfood += d.needs.food * d.residents;
                  sr += d.residents;
                }
                std::printf(
                    "seed-obj6-staffed cycle=%d pop=%lld "
                    "city_util=%lld food=%lld "
                    "treasury=%lld\n",
                    cycle, (long long)sr,
                    (long long)(sr > 0 ? sw / sr : 0),
                    (long long)(sr > 0 ? sfood / sr : 0),
                    (long long)staffed.treasury());
                assert(sr > 0);
                // Exact (slice 8a): jobs-only oversize
                // does not lift delivered food (951,
                // same as paced) -- staffing is not
                // the binding leg at paced sizing.
                // Extra jobs grow pop (1148207 vs
                // 1081053) and treasury (354.9M vs
                // 190.3M, income tax) but utility
                // eases to 909 < 914 as housing/
                // environment dilute. Jobs are a
                // growth/revenue lever, not a service
                // fix; paced sizing stands.
                static const int64_t kStaffedPop[7] = {
                    334926, 411666, 505908, 621517,
                    763087, 936337, 1148207};
                static const int64_t kStaffedUtil[7] = {
                    929, 928, 926, 923, 919, 915, 909};
                assert(sr == kStaffedPop[cycle - 18]);
                assert(sw / sr == kStaffedUtil[cycle - 18]);
                if (cycle == 24) {
                  assert(sfood / sr == 951);
                  assert(staffed.treasury() == 354935707);
                }
              }
              // Slice 8g probe: megacity levy twin.
              // 8e raised the levy cap to 50/home with
              // saturating burden; 8f sized it purely.
              // Twin from cycle 17 at 25/home
              // (25000 milli, burden 500+15000/160=593),
              // all else paced, cycles 18-24: revenue
              // vs growth/utility cost at megacity
              // scale, objective 7 still clear?
              levied.enqueue(
                  {static_cast<int64_t>(
                       levied.tick_count()) + 1,
                   sim::CommandType::
                       kSetPropertyTaxMilliPerHome,
                   25000, 0});
              for (int cycle = 18; cycle < 25; ++cycle) {
                const int64_t pop_now =
                    levied.population();
                const int64_t ct = static_cast<int64_t>(
                                       levied.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    levied.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  levied.enqueue({ct, sim::CommandType::
                                          kBuildHomes,
                                  grow, d});
                  levied.enqueue({ct, sim::CommandType::
                                          kAddJobs,
                                  grow, d});
                  levied.enqueue({ct, sim::CommandType::
                                          kAddPowerCapacity,
                                  serve, d});
                  levied.enqueue({ct, sim::CommandType::
                                          kAddWaterCapacity,
                                  serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    levied.enqueue({ct, type, serve, d});
                }
                levied.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  levied.tick();
                const auto vsums = sim::district_summaries(
                    levied.cohorts(), levied.districts(),
                    sim::deficit_austerity_milli(
                        levied.treasury()),
                    &levied.construction_queue());
                int64_t vw = 0, vr = 0;
                for (const auto& d : vsums) {
                  vw += d.utility_milli * d.residents;
                  vr += d.residents;
                }
                std::printf(
                    "seed-obj6-levied cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld "
                    "levy_month=%lld\n",
                    cycle, (long long)vr,
                    (long long)(vr > 0 ? vw / vr : 0),
                    (long long)levied.treasury(),
                    (long long)levied.last_budget()
                        .property_tax);
                assert(vr > 0);
                assert(levied.property_tax_milli_per_home()
                       == 25000);
                // Exact (slice 8g): 25/home levy is a
                // treasury lever with a steep growth
                // price at megacity scale -- treasury
                // 482M vs paced 190M and utility 946
                // vs 914 (slower growth, less dilution)
                // but pop 586679 vs 1081053, so
                // objective 7 (1M) does NOT clear by
                // cycle 24; objective 6 (500k/650)
                // clears cycle 23. Migration is the
                // growth engine and burden 593 milli
                // bites it directly; founding A/B (8e)
                // understated the cost because natural
                // increase dominates there.
                static const int64_t kLeviedPop[7] = {
                    280960, 306730, 344704, 392004,
                    447820, 512404, 586679};
                static const int64_t kLeviedUtil[7] = {
                    949, 955, 957, 956, 954, 951, 946};
                assert(vr == kLeviedPop[cycle - 18]);
                assert(vw / vr == kLeviedUtil[cycle - 18]);
                if (cycle == 23)
                  assert(sim::evaluate_objectives(
                             vr, levied.treasury(),
                             vw / vr)
                             .completed >= 6);
                if (cycle == 24) {
                  assert(levied.treasury() == 482269151);
                  assert(levied.last_budget()
                             .property_tax == 10279244);
                  assert(sim::evaluate_objectives(
                             vr, levied.treasury(),
                             vw / vr)
                             .completed < 7);
                }
              }
              // Slice 8h probe: levy 10/home twin.
              // 8e raised the levy cap to 50/home with
              // saturating burden; 8f sized it purely.
              // Twin from cycle 17 at 10/home (old cap, burden 500),
              // all else paced, cycles 18-24: revenue
              // vs growth/utility cost at megacity
              // scale, objective 7 still clear?
              levied10.enqueue(
                  {static_cast<int64_t>(
                       levied10.tick_count()) + 1,
                   sim::CommandType::
                       kSetPropertyTaxMilliPerHome,
                   10000, 0});
              for (int cycle = 18; cycle < 25; ++cycle) {
                const int64_t pop_now =
                    levied10.population();
                const int64_t ct = static_cast<int64_t>(
                                       levied10.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    levied10.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 32 : pop_now / 16;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  levied10.enqueue({ct, sim::CommandType::
                                          kBuildHomes,
                                  grow, d});
                  levied10.enqueue({ct, sim::CommandType::
                                          kAddJobs,
                                  grow, d});
                  levied10.enqueue({ct, sim::CommandType::
                                          kAddPowerCapacity,
                                  serve, d});
                  levied10.enqueue({ct, sim::CommandType::
                                          kAddWaterCapacity,
                                  serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    levied10.enqueue({ct, type, serve, d});
                }
                levied10.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  levied10.tick();
                const auto vsums = sim::district_summaries(
                    levied10.cohorts(), levied10.districts(),
                    sim::deficit_austerity_milli(
                        levied10.treasury()),
                    &levied10.construction_queue());
                int64_t vw = 0, vr = 0;
                for (const auto& d : vsums) {
                  vw += d.utility_milli * d.residents;
                  vr += d.residents;
                }
                std::printf(
                    "seed-obj6-levied10 cycle=%d pop=%lld "
                    "city_util=%lld treasury=%lld "
                    "levy_month=%lld\n",
                    cycle, (long long)vr,
                    (long long)(vr > 0 ? vw / vr : 0),
                    (long long)levied10.treasury(),
                    (long long)levied10.last_budget()
                        .property_tax);
                assert(vr > 0);
                assert(levied10.property_tax_milli_per_home()
                       == 10000);
                // Exact (slice 8h): even the old cap
                // 10/home trades growth for treasury
                // at megacity scale -- pop 664534 vs
                // paced 1081053, treasury 329.7M vs
                // 190.3M, utility 940 vs 914. The
                // burden curve (rate/20 to 500 at
                // 10/home) makes levy a deliberate
                // late-game treasury lever: objective
                // 7 wants it low, treasury objectives
                // want it high. Kept as a player
                // trade-off [GT], not retuned blind;
                // HUD must show the trade-off.
                static const int64_t kLevied10Pop[7] = {
                    289933, 324332, 371020, 428024,
                    495311, 573721, 664534};
                static const int64_t kLevied10Util[7] = {
                    946, 951, 952, 950, 948, 945, 940};
                assert(vr == kLevied10Pop[cycle - 18]);
                assert(vw / vr == kLevied10Util[cycle - 18]);
                if (cycle == 24) {
                  assert(levied10.treasury() == 329714182);
                  assert(levied10.last_budget()
                             .property_tax == 4367589);
                }
              }
              // Slice 7o probe: housing headroom. Paced
              // utility saturates ~931 with housing
              // ~800 the binding need (7l/7n). Twin
              // with homes/jobs at pop/12 (pop/24 D1),
              // services still pop/6: does housing
              // need rise and utility break the 931
              // ceiling, or does faster growth dilute
              // services back down?
              for (int cycle = 0; cycle < 12; ++cycle) {
                const int64_t pop_now = housed.population();
                const int64_t ct = static_cast<int64_t>(
                                       housed.tick_count()) +
                                   1;
                for (int32_t d : {0, 1, 2})
                  for (const auto& c :
                       sim::maintain_service_commands(
                           d, 100000, ct))
                    housed.enqueue(c);
                for (int32_t d : {0, 1, 2}) {
                  const int64_t grow =
                      d == 1 ? pop_now / 24 : pop_now / 12;
                  const int64_t serve =
                      d == 1 ? pop_now / 12 : pop_now / 6;
                  housed.enqueue({ct, sim::CommandType::
                                          kBuildHomes,
                                  grow, d});
                  housed.enqueue({ct, sim::CommandType::
                                          kAddJobs,
                                  grow, d});
                  housed.enqueue({ct, sim::CommandType::
                                          kAddPowerCapacity,
                                  serve, d});
                  housed.enqueue({ct, sim::CommandType::
                                          kAddWaterCapacity,
                                  serve, d});
                  for (auto type :
                       {sim::CommandType::
                            kAddFoodCapacity,
                        sim::CommandType::
                            kAddHealthCapacity,
                        sim::CommandType::
                            kAddEducationCapacity,
                        sim::CommandType::
                            kAddLeisureCapacity,
                        sim::CommandType::
                            kAddSafetyCapacity,
                        sim::CommandType::
                            kAddTransportCapacity,
                        sim::CommandType::
                            kAddGreenCapacity})
                    housed.enqueue({ct, type, serve, d});
                }
                housed.tick();
                for (int i = 0; i < 6 * 3600 - 1; ++i)
                  housed.tick();
                const auto hsums = sim::district_summaries(
                    housed.cohorts(), housed.districts(),
                    sim::deficit_austerity_milli(
                        housed.treasury()),
                    &housed.construction_queue());
                int64_t hw = 0, hr = 0, hh = 0;
                for (const auto& d : hsums) {
                  hw += d.utility_milli * d.residents;
                  hh += d.needs.housing * d.residents;
                  hr += d.residents;
                }
                std::printf(
                    "seed-obj4-housed cycle=%d pop=%lld "
                    "city_util=%lld housing=%lld "
                    "treasury=%lld\n",
                    cycle, (long long)hr,
                    (long long)(hr > 0 ? hw / hr : 0),
                    (long long)(hr > 0 ? hh / hr : 0),
                    (long long)housed.treasury());
                assert(hr > 0);
                // Exact (slice 7o): homes/jobs at
                // pop/12 raise housing need to 857
                // (paced ~820) and pop to 163523 by
                // cycle 11, but utility 867 stays
                // well under paced 928 -- growth
                // dilution of services costs more
                // than housing headroom gains. The
                // paced pop/16 + services pop/6
                // ratio is the better policy; the
                // 931 ceiling is not a housing cap.
                static const int64_t kHousedPop[12] = {
                    8851, 11686, 15405, 20204, 26384,
                    34363, 44661, 57957, 75172, 97444,
                    126219, 163523};
                static const int64_t kHousedUtil[12] = {
                    801, 822, 831, 839, 845, 850,
                    854, 858, 861, 864, 866, 867};
                assert(hr == kHousedPop[cycle]);
                assert(hw / hr == kHousedUtil[cycle]);
              }
            } else {
              assert(rsum == 6697);
              assert(wsum / rsum == 588);
            }
          }
        }
        // Early-build probe (slice 6i): HUD says
        // hint=grow-build-homes+jobs from month 1, but
        // idle already gates at month 4 via zoning.
        // Does building +500 homes/+300 jobs in D0 at
        // start reach pop 1000 sooner, or is the hint
        // asking for spend that changes nothing?
        auto early = shell_start();
        early.enqueue({1, sim::CommandType::kBuildHomes,
                       500, 0});
        early.enqueue({1, sim::CommandType::kAddJobs,
                       300, 0});
        int64_t early_gate = -1;
        for (int month = 1; month <= 6; ++month) {
          for (int i = 0; i < 3600; ++i) early.tick();
          std::printf(
              "shell-start early-build m%d pop=%lld "
              "treasury=%lld\n",
              month,
              static_cast<long long>(early.population()),
              static_cast<long long>(early.treasury()));
          if (early_gate < 0 &&
              early.population() >= 1000)
            early_gate = month;
        }
        std::printf("shell-start early_gate=%lld\n",
                    static_cast<long long>(early_gate));
        // Hint is honest: early building halves the
        // wait (gate month 2 vs idle month 4) and the
        // extra residents repay the 19000 build cost
        // in tax within the same window (treasury at
        // month 4 is higher than idle despite spend).
        assert(early_gate == 2);
        assert(early.treasury() > 600000);
        // Full-loop probe (slice 6j): shell start ->
        // idle to D2 gate (month 4) -> found + seed D2
        // -> how many more months to the D3 gate with
        // no further builds? Slice 6c seeded from a
        // synthetic pop-1000 city and asymptoted; the
        // real start has the founding pair still
        // growing, so the answer may differ.
        auto loop = shell_start();
        for (int i = 0; i < 4 * 3600; ++i) loop.tick();
        const int64_t lt0 =
            static_cast<int64_t>(loop.tick_count()) + 1;
        loop.enqueue({lt0, sim::CommandType::kFoundDistrict,
                      0, 2});
        loop.tick();
        assert(loop.districts().size() == 3);
        const int64_t lt1 =
            static_cast<int64_t>(loop.tick_count()) + 1;
        loop.enqueue({lt1, sim::CommandType::kBuildHomes,
                      500, 2});
        loop.enqueue({lt1, sim::CommandType::kAddJobs,
                      300, 2});
        loop.enqueue({lt1,
                      sim::CommandType::kAddFoodCapacity,
                      500, 2});
        loop.enqueue({lt1,
                      sim::CommandType::kAddHealthCapacity,
                      500, 2});
        loop.enqueue(
            {lt1, sim::CommandType::kAddEducationCapacity,
             500, 2});
        loop.enqueue({lt1,
                      sim::CommandType::kAddPowerCapacity,
                      500, 2});
        loop.enqueue({lt1,
                      sim::CommandType::kAddWaterCapacity,
                      500, 2});
        int64_t d3_month = -1;
        for (int month = 5; month <= 24; ++month) {
          for (int i = 0; i < 3600; ++i) loop.tick();
          const auto q = sim::expansion_quote(
              3, loop.population(), loop.treasury());
          std::printf(
              "shell-start loop m%d pop=%lld "
              "treasury=%lld eligible=%d affordable=%d\n",
              month,
              static_cast<long long>(loop.population()),
              static_cast<long long>(loop.treasury()),
              q.eligible ? 1 : 0, q.affordable ? 1 : 0);
          assert(loop.treasury() >= 0);
          if (d3_month < 0 && q.eligible && q.affordable)
            d3_month = month;
        }
        std::printf("shell-start d3_month=%lld\n",
                    static_cast<long long>(d3_month));
        // One seed carries the real start to D3:
        // gate at month 11 total (slice 6z occupancy
        // housing speeds migration; was month 12).
        // Expansion cadence from a fresh city: D2
        // month 4 (month 2 if building early), D3
        // month 11.
        assert(d3_month == 10);
        // Objectives + D1-role probe (slices 6k/6l):
        // same full loop extended to month 36 with no
        // builds after the D2 seed. When do objectives
        // 1 (pop 1000) and 2 (pop 5000, solvent)
        // complete, what utility does the HUD show, and
        // does D1 (the small founding suburb, 200 homes)
        // grow, stagnate, or drain into D0/D2?
        auto obj = shell_start();
        int64_t obj1_month = -1, obj2_month = -1;
        int64_t final_utility = -1, final_d1 = -1;
        for (int month = 1; month <= 36; ++month) {
          if (month == 5) {
            const int64_t ot0 =
                static_cast<int64_t>(obj.tick_count()) + 1;
            obj.enqueue({ot0,
                         sim::CommandType::kFoundDistrict,
                         0, 2});
            obj.tick();
            const int64_t ot1 =
                static_cast<int64_t>(obj.tick_count()) + 1;
            obj.enqueue({ot1, sim::CommandType::kBuildHomes,
                         500, 2});
            obj.enqueue({ot1, sim::CommandType::kAddJobs,
                         300, 2});
            obj.enqueue(
                {ot1, sim::CommandType::kAddFoodCapacity,
                 500, 2});
            obj.enqueue(
                {ot1, sim::CommandType::kAddHealthCapacity,
                 500, 2});
            obj.enqueue(
                {ot1,
                 sim::CommandType::kAddEducationCapacity,
                 500, 2});
            obj.enqueue(
                {ot1, sim::CommandType::kAddPowerCapacity,
                 500, 2});
            obj.enqueue(
                {ot1, sim::CommandType::kAddWaterCapacity,
                 500, 2});
          }
          for (int i = 0; i < 3600; ++i) obj.tick();
          const auto sums = sim::district_summaries(
              obj.cohorts(), obj.districts(),
              sim::deficit_austerity_milli(obj.treasury()),
              &obj.construction_queue());
          int64_t weighted = 0, residents = 0;
          for (const auto& d : sums) {
            weighted += d.utility_milli * d.residents;
            residents += d.residents;
          }
          const int64_t utility =
              residents > 0 ? weighted / residents : 0;
          const auto prog = sim::evaluate_objectives(
              obj.population(), obj.treasury(), utility);
          if (obj1_month < 0 && prog.completed >= 1)
            obj1_month = month;
          if (obj2_month < 0 && prog.completed >= 2)
            obj2_month = month;
          std::printf(
              "shell-start obj m%d pop=%lld treasury=%lld "
              "utility=%lld completed=%lld paid=%lld "
              "D0=%lld D1=%lld D2=%lld\n",
              month,
              static_cast<long long>(obj.population()),
              static_cast<long long>(obj.treasury()),
              static_cast<long long>(utility),
              static_cast<long long>(prog.completed),
              static_cast<long long>(obj.objectives_paid()),
              static_cast<long long>(
                  sums.size() > 0 ? sums[0].residents : -1),
              static_cast<long long>(
                  sums.size() > 1 ? sums[1].residents : -1),
              static_cast<long long>(
                  sums.size() > 2 ? sums[2].residents : -1));
          assert(obj.treasury() >= 0);
          final_utility = utility;
          final_d1 =
              sums.size() > 1 ? sums[1].residents : -1;
        }
        std::printf(
            "shell-start obj1_month=%lld obj2_month=%lld\n",
            static_cast<long long>(obj1_month),
            static_cast<long long>(obj2_month));
        // Objective 1 lands exactly at the D2 gate
        // (month 4, grant paid same month). Objective
        // 2 (pop 5000) is unreachable by month 36 on
        // one seed: pop asymptotes ~2688 (slice 6z
        // re-baseline, was ~2470) and utility dilutes
        // to 496 as services are outgrown, so the
        // mid-game decision is services + more
        // building, not waiting. D1 neither drains
        // nor booms: 100 -> ~337 residents, a stable
        // ~13% suburb share.
        assert(obj1_month == 4);
        assert(obj2_month == -1);
        assert(obj.population() > 2600 &&
               obj.population() < 2750);
        assert(final_utility > 450 && final_utility < 550);
        assert(final_d1 > 320 && final_d1 < 360);
        assert(obj.objectives_paid() == 1);
        // D3-seed continuation probe (slice 6n): active
        // player founds + seeds D3 at the month-12 gate
        // (slice 6j), then no further builds. Does the
        // second seed carry pop to objective 2 (5000),
        // and what happens to utility with two seeded
        // districts diluting founding services?
        auto cont = shell_start();
        auto seed_district = [](sim::Sim& sim, int64_t d) {
          const int64_t t =
              static_cast<int64_t>(sim.tick_count()) + 1;
          sim.enqueue({t, sim::CommandType::kBuildHomes,
                       500, d});
          sim.enqueue({t, sim::CommandType::kAddJobs, 300,
                       d});
          sim.enqueue({t,
                       sim::CommandType::kAddFoodCapacity,
                       500, d});
          sim.enqueue({t,
                       sim::CommandType::kAddHealthCapacity,
                       500, d});
          sim.enqueue(
              {t, sim::CommandType::kAddEducationCapacity,
               500, d});
          sim.enqueue({t,
                       sim::CommandType::kAddPowerCapacity,
                       500, d});
          sim.enqueue({t,
                       sim::CommandType::kAddWaterCapacity,
                       500, d});
        };
        int64_t cont_obj2 = -1;
        for (int month = 1; month <= 48; ++month) {
          if (month == 5 || month == 13) {
            const int64_t d = month == 5 ? 2 : 3;
            const int64_t ft =
                static_cast<int64_t>(cont.tick_count()) + 1;
            cont.enqueue(
                {ft, sim::CommandType::kFoundDistrict, 0, d});
            cont.tick();
            seed_district(cont, d);
          }
          for (int i = 0; i < 3600; ++i) cont.tick();
          const auto sums = sim::district_summaries(
              cont.cohorts(), cont.districts(),
              sim::deficit_austerity_milli(cont.treasury()),
              &cont.construction_queue());
          int64_t weighted = 0, residents = 0;
          for (const auto& dd : sums) {
            weighted += dd.utility_milli * dd.residents;
            residents += dd.residents;
          }
          const int64_t utility =
              residents > 0 ? weighted / residents : 0;
          const auto prog = sim::evaluate_objectives(
              cont.population(), cont.treasury(), utility);
          if (cont_obj2 < 0 && prog.completed >= 2)
            cont_obj2 = month;
          if (month % 6 == 0 || month == 12 || month == 13)
            std::printf(
                "shell-start cont m%d pop=%lld "
                "treasury=%lld utility=%lld completed=%lld "
                "paid=%lld\n",
                month,
                static_cast<long long>(cont.population()),
                static_cast<long long>(cont.treasury()),
                static_cast<long long>(utility),
                static_cast<long long>(prog.completed),
                static_cast<long long>(
                    cont.objectives_paid()));
          assert(cont.treasury() >= 0);
        }
        std::printf("shell-start cont_obj2=%lld\n",
                    static_cast<long long>(cont_obj2));
        // Two seeds still asymptote below objective 2
        // (pop ~3496 at month 48, utility 454; slice
        // 6z re-baseline):
        // expansion alone never reaches 5000, each
        // seeded district adds ~700 residents against
        // +1000 pop gates, so densifying existing
        // districts (the grow-build-homes+jobs hint)
        // is the required mid-game action, and the
        // dilution hint (6m) fires throughout.
        assert(cont_obj2 == -1);
        assert(cont.population() > 3400 &&
               cont.population() < 3600);
        assert(cont.objectives_paid() == 1);
        // Densification probe (slice 6o):
        // same two-seed leg plus a seed-sized build
        // round every 6 months rotating districts.
        // When does objective 2 (pop 5000) land, and
        // does utility recover above 600?
        auto dens = shell_start();
        int64_t dens_obj2 = -1, dens_util600 = -1;
        for (int month = 1; month <= 48; ++month) {
          if (month == 5 || month == 13) {
            const int64_t d = month == 5 ? 2 : 3;
            const int64_t ft =
                static_cast<int64_t>(dens.tick_count()) + 1;
            dens.enqueue(
                {ft, sim::CommandType::kFoundDistrict, 0, d});
            dens.tick();
            seed_district(dens, d);
          }
          if (month % 6 == 0) {
            const int64_t d =
                (month / 6) % 3 == 0 ? 0
                : (month / 6) % 3 == 1 ? 2 : 3;
            if (static_cast<int64_t>(
                    dens.districts().size()) > d)
              seed_district(dens, d);
          }
          for (int i = 0; i < 3600; ++i) dens.tick();
          const auto sums = sim::district_summaries(
              dens.cohorts(), dens.districts(),
              sim::deficit_austerity_milli(dens.treasury()),
              &dens.construction_queue());
          int64_t weighted = 0, residents = 0;
          for (const auto& dd : sums) {
            weighted += dd.utility_milli * dd.residents;
            residents += dd.residents;
          }
          const int64_t utility =
              residents > 0 ? weighted / residents : 0;
          const auto prog = sim::evaluate_objectives(
              dens.population(), dens.treasury(), utility);
          if (dens_obj2 < 0 && prog.completed >= 2)
            dens_obj2 = month;
          if (month > 12 && dens_util600 < 0 &&
              utility >= 600)
            dens_util600 = month;
          if (month % 6 == 0)
            std::printf(
                "shell-start dens m%d pop=%lld "
                "treasury=%lld utility=%lld completed=%lld "
                "paid=%lld\n",
                month,
                static_cast<long long>(dens.population()),
                static_cast<long long>(dens.treasury()),
                static_cast<long long>(utility),
                static_cast<long long>(prog.completed),
                static_cast<long long>(
                    dens.objectives_paid()));
          assert(dens.treasury() >= 0);
        }
        std::printf(
            "shell-start dens_obj2=%lld dens_util600=%lld\n",
            static_cast<long long>(dens_obj2),
            static_cast<long long>(dens_util600));
        // Active densification reaches objective 2 at
        // month 31 (slice 6z re-baseline; pop 6772 by
        // month 48, grant 2 paid), but utility never
        // recovers to 600 despite seed-sized service
        // rounds every 6 months (445 at month 48):
        // the bundle's
        // service ratio does not restore utility at
        // scale, so the 6m hint alone may not be
        // actionable -- utility formula/ratio probe
        // queued before any tune.
        assert(dens_obj2 == 30);
        assert(dens_util600 == -1);
        assert(dens.population() > 6000);
        assert(dens.objectives_paid() == 2);
        // Utility decomposition probe (slice 6p): at
        // dens month 48, which needs drag utility to
        // ~382, and would scaling service capacity
        // alone (same housing/employed/condition)
        // restore 600? Pure recompute, no sim change.
        {
          const auto sums = sim::district_summaries(
              dens.cohorts(), dens.districts(),
              sim::deficit_austerity_milli(dens.treasury()),
              &dens.construction_queue());
          int64_t d2_leisure = -1, d2_scale2_util = -1;
          for (const auto& d : sums) {
            const int64_t housing =
                sim::housing_need_milli(d.residents,
                                        d.homes * 3);
            if (d.district == 2)
              d2_leisure = d.needs.leisure;
            const auto needs =
                sim::needs_from_services_staffed(
                    housing, d.services, d.residents,
                    d.employed, d.condition, 1000, d.homes,
                    d.jobs, d.goods_stock);
            std::printf(
                "util-decomp d%lld res=%lld homes=%lld "
                "empl=%lld util=%lld needs h=%lld f=%lld "
                "he=%lld ed=%lld le=%lld sa=%lld tr=%lld "
                "en=%lld staff f=%lld he=%lld ed=%lld "
                "cap/res f=%lld he=%lld ed=%lld le=%lld "
                "sa=%lld tr=%lld gr=%lld\n",
                (long long)d.district,
                (long long)d.residents,
                (long long)d.homes, (long long)d.employed,
                (long long)d.utility_milli,
                (long long)needs.housing,
                (long long)needs.food,
                (long long)needs.health,
                (long long)needs.education,
                (long long)needs.leisure,
                (long long)needs.safety,
                (long long)needs.transport,
                (long long)needs.environment,
                (long long)d.staffing.food,
                (long long)d.staffing.health,
                (long long)d.staffing.education,
                (long long)(d.residents
                    ? d.services.food_capacity * 1000 /
                          d.residents : 0),
                (long long)(d.residents
                    ? d.services.health_capacity * 1000 /
                          d.residents : 0),
                (long long)(d.residents
                    ? d.services.education_capacity * 1000 /
                          d.residents : 0),
                (long long)(d.residents
                    ? d.services.leisure_capacity * 1000 /
                          d.residents : 0),
                (long long)(d.residents
                    ? d.services.safety_capacity * 1000 /
                          d.residents : 0),
                (long long)(d.residents
                    ? d.services.transport_capacity * 1000 /
                          d.residents : 0),
                (long long)(d.residents
                    ? d.services.green_capacity * 1000 /
                          d.residents : 0));
            for (int64_t scale : {2, 4, 8, 64}) {
              sim::DistrictServices s = d.services;
              s.food_capacity *= scale;
              s.health_capacity *= scale;
              s.education_capacity *= scale;
              s.leisure_capacity *= scale;
              s.safety_capacity *= scale;
              s.transport_capacity *= scale;
              s.green_capacity *= scale;
              const auto n2 =
                  sim::needs_from_services_staffed(
                      housing, s, d.residents, d.employed,
                      d.condition, 1000, d.homes, d.jobs,
                      d.goods_stock);
              if (d.district == 2 && scale == 2)
                d2_scale2_util =
                    sim::district_utility_milli(n2);
              std::printf(
                  "util-decomp d%lld scale=%lld util=%lld "
                  "needs f=%lld he=%lld ed=%lld le=%lld "
                  "sa=%lld tr=%lld en=%lld\n",
                  (long long)d.district, (long long)scale,
                  (long long)sim::district_utility_milli(n2),
                  (long long)n2.food, (long long)n2.health,
                  (long long)n2.education,
                  (long long)n2.leisure, (long long)n2.safety,
                  (long long)n2.transport,
                  (long long)n2.environment);
            }
          }
          // Seeded D2 never got leisure/safety/
          // transport/green (seed bundle builds only
          // food/health/education): those needs are 0
          // and doubling every built capacity still
          // caps utility at 532 < 600 (slice 6z
          // re-baseline, was 448). The fix is
          // building the missing four (6q names them),
          // not more of the built three.
          assert(d2_leisure == 0);
          assert(d2_scale2_util == 594);
        }
      }
      // Grant wiring (slice 5b): twin cities past 1k pop,
      // one with paid mark preset. After one month the
      // unpaid twin is exactly the 25k grant richer and
      // paid=1; a second month pays nothing again.
      auto grant_city = [](int64_t paid) {
        sim::CohortTable cohorts;
        cohorts.append_row(0);
        cohorts.residents[0] = 1200;
        cohorts.employed[0] = 600;
        sim::DistrictTable districts;
        districts.append_row(0);
        districts.homes[0] = 1000;
        districts.jobs[0] = 600;
        districts.food_capacity[0] = 2000;
        districts.health_capacity[0] = 2000;
        districts.education_capacity[0] = 2000;
        districts.leisure_capacity[0] = 2000;
        districts.safety_capacity[0] = 2000;
        districts.transport_capacity[0] = 2000;
        districts.green_capacity[0] = 2000;
        districts.power_capacity[0] = 2000;
        districts.water_capacity[0] = 2000;
        return sim::Sim::restore(
            42, 0, cohorts, districts, 100000, 100, 1000,
            sim::ConstructionQueue{}, sim::ZoningTable{},
            sim::PlacementGrid(0), {}, sim::RoadGrid(0),
            paid);
      };
      auto unpaid = grant_city(0);
      auto prepaid = grant_city(1);
      for (int i = 0; i < 3600; ++i) {
        unpaid.tick();
        prepaid.tick();
      }
      assert(unpaid.population() >= 1000);
      assert(unpaid.objectives_paid() == 1);
      assert(unpaid.last_objective_grant() == 25000);
      assert(prepaid.last_objective_grant() == 0);
      assert(unpaid.treasury() - prepaid.treasury() == 25000);
      for (int i = 0; i < 3600; ++i) unpaid.tick();
      assert(unpaid.objectives_paid() == 1);
      assert(unpaid.last_objective_grant() == 0);
    }
    // Placement grid (ADR 0021 slice 1): exact occupancy,
    // fail-closed hostile input, ground mapping consistent
    // with district_at_ground.
    {
      sim::PlacementGrid g(2);
      assert(g.district_count() == 2 && g.total_occupied() == 0);
      assert(g.place(0, 0, 0));
      assert(!g.place(0, 0, 0));       // occupied: no mutation
      assert(g.place(0, 63, 63));
      assert(g.place(1, 0, 0));
      assert(g.occupied(0, 0, 0) && g.occupied(1, 0, 0));
      assert(!g.occupied(0, 1, 0));
      assert(g.occupied_count(0) == 2);
      assert(g.occupied_count(1) == 1);
      assert(g.total_occupied() == 3);
      assert(!g.place(2, 0, 0) && !g.place(-1, 0, 0));
      assert(!g.place(0, 64, 0) && !g.place(0, 0, -1));
      assert(g.total_occupied() == 3);
      assert(g.clear(0, 0, 0) && !g.clear(0, 0, 0));
      assert(g.total_occupied() == 2);
      sim::PlacementGrid empty(0);
      assert(!empty.place(0, 0, 0) && empty.total_occupied() == 0);
      sim::PlacementGrid neg(-5);
      assert(!neg.place(0, 0, 0));
      // Ground mapping: centre of district 0 -> local 32,32;
      // district matches district_at_ground everywhere sampled.
      auto c0 = sim::placement_cell_at_ground(0, 0, 2);
      assert(c0 && c0->district == 0 && c0->local_x == 32 &&
             c0->local_z == 32);
      auto c1 = sim::placement_cell_at_ground(300, 0, 2);
      assert(c1 && c1->district == 1);
      assert(c1->local_x == (300 - 256) / 8);
      for (double x = -700; x <= 700; x += 37.5)
        for (double z = -700; z <= 700; z += 41.25) {
          auto cell = sim::placement_cell_at_ground(x, z, 9);
          auto dist = sim::district_at_ground(x, z, 9);
          assert(cell.has_value() == dist.has_value());
          if (cell) {
            assert(cell->district == *dist);
            assert(cell->local_x >= 0 && cell->local_x < 64);
            assert(cell->local_z >= 0 && cell->local_z < 64);
          }
        }
      assert(!sim::placement_cell_at_ground(
          std::numeric_limits<double>::quiet_NaN(), 0, 2));
      // Hash changes with occupancy, stable when unchanged.
      const uint64_t h0 = g.hash();
      assert(g.hash() == h0);
      assert(g.place(1, 5, 5));
      assert(g.hash() != h0);
      // Slice 2a AVPL codec: round-trip exact, corrupt fails
      // closed (magic/version/reserved/length/total/hash).
      auto bytes = sim::encode_placement(g);
      assert(bytes.size() == 24 + 2 * 64 * 16);
      auto back = sim::decode_placement(bytes.data(), bytes.size());
      assert(back && back->district_count() == 2);
      assert(back->total_occupied() == g.total_occupied());
      assert(back->hash() == g.hash());
      assert(back->occupied(0, 63, 63) && back->occupied(1, 5, 5));
      assert(!sim::decode_placement(bytes.data(), bytes.size() - 1));
      assert(!sim::decode_placement(nullptr, bytes.size()));
      for (size_t off : {size_t{0}, size_t{4}, size_t{6},
                         size_t{12}, size_t{16}, size_t{40}}) {
        auto bad = bytes;
        bad[off] ^= 0xFF;
        assert(!sim::decode_placement(bad.data(), bad.size()));
      }
      // Empty grid round-trips; hostile district count capped.
      sim::PlacementGrid none(0);
      auto nb = sim::encode_placement(none);
      auto nback = sim::decode_placement(nb.data(), nb.size());
      assert(nback && nback->district_count() == 0);
      auto huge = nb;
      huge[8] = 0xFF; huge[9] = 0xFF;  // 65535 districts
      assert(!sim::decode_placement(huge.data(), huge.size()));
      // Reservation lifecycle (slice 2b core): reserve
      // blocks place/re-reserve, complete occupies, release
      // frees, codec round-trips reservations.
      assert(g.reserve(0, 10, 10));
      assert(g.reserved(0, 10, 10) && g.total_reserved() == 1);
      assert(!g.reserve(0, 10, 10) && !g.place(0, 10, 10));
      assert(!g.complete(0, 11, 11));
      auto rb = sim::encode_placement(g);
      auto rback = sim::decode_placement(rb.data(), rb.size());
      assert(rback && rback->reserved(0, 10, 10));
      assert(rback->total_reserved() == 1);
      assert(rback->hash() == g.hash());
      assert(g.complete(0, 10, 10));
      assert(g.occupied(0, 10, 10) && g.total_reserved() == 0);
      assert(g.reserve(1, 1, 1) && g.release_reserved(1, 1, 1));
      assert(!g.release_reserved(1, 1, 1));
      assert(g.place(1, 1, 1));  // freed cell placeable again
      // from_words size mismatch fails closed.
      assert(sim::PlacementGrid::from_words(2, {1, 2})
                 .district_count() == 0);
      // Slice 5a footprint rects: table, atomic reserve/
      // complete/release/clear, edge+overlap fail closed
      // with zero mutation (hash unchanged).
      assert(sim::footprint_for_tool_id(1)->cells() == 1);
      assert(sim::footprint_for_tool_id(4)->cells() == 4);
      assert(sim::footprint_for_tool_id(12)->width == 2);
      assert(sim::footprint_for_tool_id(13)->cells() == 1);
      assert(!sim::footprint_for_tool_id(0));
      assert(!sim::footprint_for_tool_id(15));
      assert(!sim::footprint_for_tool_id(999999));
      assert(sim::footprint_for_kind(0)->cells() == 1);
      assert(sim::footprint_for_kind(11)->cells() == 4);
      assert(!sim::footprint_for_kind(-1));
      assert(!sim::footprint_for_kind(12));
      sim::PlacementGrid fg(2);
      assert(fg.reserve_rect(0, 10, 10, 2, 2));
      assert(fg.total_reserved() == 4 && fg.reserved(0, 11, 11));
      const uint64_t fh = fg.hash();
      assert(!fg.reserve_rect(0, 11, 11, 2, 2));  // overlap
      assert(!fg.reserve_rect(0, 63, 0, 2, 2));   // edge x
      assert(!fg.reserve_rect(0, 0, 63, 2, 2));   // edge z
      assert(!fg.reserve_rect(0, 0, 0, 0, 2));    // hostile w
      assert(!fg.reserve_rect(0, 0, 0, 9, 1));    // over max
      assert(!fg.reserve_rect(2, 0, 0, 1, 1));    // district
      assert(!fg.complete_rect(0, 11, 10, 2, 2)); // wrong anchor
      assert(!fg.clear_rect(0, 10, 10, 2, 2));    // not occupied
      assert(fg.hash() == fh && fg.total_reserved() == 4);
      assert(fg.complete_rect(0, 10, 10, 2, 2));
      assert(fg.total_occupied() == 4 && fg.total_reserved() == 0);
      assert(!fg.release_rect(0, 10, 10, 2, 2));
      assert(fg.clear_rect(0, 10, 10, 2, 2));
      assert(fg.total_occupied() == 0);
      assert(fg.reserve_rect(1, 62, 62, 2, 2));  // far corner ok
      assert(fg.release_rect(1, 62, 62, 2, 2));
      assert(fg.total_reserved() == 0);
      // Preview validity mirrors reserve exactly, no mutation.
    const uint64_t preview_hash = fg.hash();
    assert(sim::can_place_tool(fg, 0, 20, 20, 4));   // 2x2 free
    assert(!sim::can_place_tool(fg, 0, 63, 20, 4));  // edge
    assert(sim::can_place_tool(fg, 0, 63, 20, 1));   // 1x1 fits
    assert(!sim::can_place_tool(fg, 0, 20, 20, 99));
    assert(!sim::can_place_tool(fg, 9, 20, 20, 1));
    assert(fg.hash() == preview_hash);
    std::printf("placement footprint rect ok\n");
    }
    std::printf("geography slice1 cell99=%d,%d dist=%lld\n",
                geo.grid_x[99], geo.grid_y[99],
                (long long)sim::grid_distance({0,0},{3,-4}));
  }
  // ADR 0015 slice 1: congestion core exact values.
  {
    assert(sim::congestion_milli(0, 0) == 0);
    assert(sim::congestion_milli(10, 0) == 2000);
    assert(sim::congestion_milli(500, 1000) == 500);
    assert(sim::congestion_milli(1000, 1000) == 1000);
    assert(sim::congestion_milli(999999, 1) == 2000);
    assert(sim::congestion_milli(-5, 100) == 0);
    assert(sim::travel_time_factor_milli(0) == 1000);
    assert(sim::travel_time_factor_milli(500) == 1250);
    assert(sim::travel_time_factor_milli(1000) == 2000);
    assert(sim::travel_time_factor_milli(2000) == 5000);
    assert(sim::travel_time_factor_milli(99999) == 5000);
    assert(sim::commute_utility_penalty_milli(0, 0) == 0);
    assert(sim::commute_utility_penalty_milli(1000, 0) == 100);
    assert(sim::commute_utility_penalty_milli(0, 3) == 60);
    assert(sim::commute_utility_penalty_milli(2000, 99) == 300);
    assert(sim::commute_utility_penalty_milli(-1, -1) == 0);
    std::printf("congestion core ok\n");
  }

  // ADR 0015 slice 2: commuter matrix + congestion summary.
  {
    sim::CohortTable t;
    t.resize(3);
    t.district = {0, 1, 2};
    t.residents = {1000, 1000, 100};  // eligible 850/850/85
    sim::DistrictTable d;
    d.append_row(0); d.jobs[0] = 300;
    d.append_row(1); d.jobs[1] = 0;
    d.append_row(2); d.jobs[2] = 500;  // surplus 415 from d1
    d.transport_capacity[1] = 415;     // load 415 -> cong 1000
    d.transport_capacity[2] = 830;     // load 415 -> cong 500
    auto flows = sim::commuter_flows(t, d);
    assert(flows.size() == 3);
    assert(flows[0].commuters_out == 0 && flows[0].commuters_in == 0);
    assert(flows[1].commuters_out == 415 && flows[1].commuters_in == 0);
    assert(flows[2].commuters_out == 0 && flows[2].commuters_in == 415);
    auto sums = sim::district_summaries(t, d);
    assert(sums.size() == 3);
    assert(sums[0].congestion_milli == 0);
    assert(sums[1].commuters_out == 415 &&
           sums[1].congestion_milli == 1000);
    assert(sums[2].commuters_in == 415 &&
           sums[2].congestion_milli == 500);
    // Assignment report agrees; no transport -> cap 2000.
    d.transport_capacity[1] = 0;
    auto r = sim::assign_employment_districts(&t, d);
    assert(r.applied && r.flows.size() == 3 &&
           r.flows[1].commuters_out == r.commuters);
    assert(sim::district_summaries(t, d)[1].congestion_milli == 2000);
    // Broken table fails closed.
    t.employed[0] = t.residents[0] + 1;
    assert(sim::commuter_flows(t, d).empty());
    std::printf("commuter matrix ok out1=415 cong=1000/500\n");
  }

  // ADR 0015 slice 3: commute penalty in utility/migration.
  {
    // Exact helper values: 415 out over 1 cell, 1000
    // residents, no transport -> base 220, share 415 ->
    // 91. Ample transport -> base 20 -> 8. Nobody out -> 0.
    sim::CommuterFlow f;
    f.district = 1;
    f.commuters_out = 415;
    f.commuter_cells_out = 415;
    assert(sim::district_commute_penalty_milli(f, 0, 1000) == 91);
    assert(sim::district_commute_penalty_milli(f, 100000, 1000) == 8);
    assert(sim::district_commute_penalty_milli(f, 0, 0) == 0);
    sim::CommuterFlow none;
    assert(sim::district_commute_penalty_milli(none, 0, 1000) == 0);
    // A/B twin: homes in d0, all jobs in d1, so residents
    // commute; transport capacity 0 vs 600 (ample would bankrupt upkeep), 12 months.
    auto city = [](int64_t transport) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = transport;
      dt.green_capacity[0] = 3000;
      dt.power_capacity[0] = 1300;
      dt.water_capacity[0] = 1300;
      dt.append_row(1);
      dt.jobs[1] = 2000;
      dt.power_capacity[1] = 1300;
      dt.water_capacity[1] = 1300;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim congested = city(0);
    sim::Sim ample = city(600);
    auto c0 = sim::district_summaries(congested.cohorts(),
                                      congested.districts());
    auto a0 = sim::district_summaries(ample.cohorts(),
                                      ample.districts());
    assert(c0[0].commuters_out == 425 && a0[0].commuters_out == 425);
    assert(c0[0].congestion_milli == 2000);
    assert(c0[0].utility_milli < a0[0].utility_milli);
    for (int i = 0; i < 3600 * 12; ++i) {
      congested.tick();
      ample.tick();
    }
    assert(ample.population() > congested.population());
    std::printf("congestion slice3 util=%lld/%lld pop12=%lld/%lld\n",
                (long long)c0[0].utility_milli,
                (long long)a0[0].utility_milli,
                (long long)congested.population(),
                (long long)ample.population());
  }
  // ADR 0016 slice 1: transit mode-split core.
  {
    // No transit built: everyone drives (pre-0016 world).
    auto none = sim::split_commuters(1000, 0);
    assert(none.road_riders == 1000 && none.transit_riders == 0);
    assert(sim::road_congestion_milli(1000, 500, 0) ==
           sim::congestion_milli(1000, 500));
    assert(sim::transit_crowding_milli(1000, 0) == 0);
    // Ample transit: willing share 600 per mille rides.
    auto ample = sim::split_commuters(1000, 100000);
    assert(ample.transit_riders == 600 &&
           ample.road_riders == 400);
    assert(sim::road_congestion_milli(1000, 500, 100000) == 800);
    assert(sim::transit_crowding_milli(1000, 100000) == 6);
    // Scarce transit: capacity binds, rest drive.
    auto scarce = sim::split_commuters(1000, 250);
    assert(scarce.transit_riders == 250 &&
           scarce.road_riders == 750);
    assert(sim::transit_crowding_milli(1000, 250) == 1000);
    // Crowding penalty bounds: full 25, cap 50, hostile 0.
    assert(sim::transit_crowding_penalty_milli(0) == 0);
    assert(sim::transit_crowding_penalty_milli(1000) == 25);
    assert(sim::transit_crowding_penalty_milli(99999) == 50);
    assert(sim::transit_crowding_penalty_milli(-5) == 0);
    // Hostile/edge inputs clamp, conservation exact.
    assert(sim::split_commuters(-10, 100).road_riders == 0);
    assert(sim::split_commuters(100, -5).transit_riders == 0);
    assert(sim::split_commuters(0, 100).transit_riders == 0);
    for (int64_t c = 0; c <= 5000; c += 137) {
      for (int64_t cap = 0; cap <= 5000; cap += 251) {
        auto sp = sim::split_commuters(c, cap);
        assert(sp.road_riders + sp.transit_riders == c);
        assert(sp.transit_riders <= cap);
        assert(sp.transit_riders * 1000 <= c * 600 + 999);
      }
    }
    std::printf("transit core ok ample=600/400 scarce=250/750\n");
  }

  // ADR 0016 slice 2: transit state, command, snapshot.
  {
    // District payload v7 round-trips transit+goods; legacy
    // v5 payload decodes with transit 0 (migration), corrupt
    // v7 fails closed.
    sim::DistrictTable dt;
    dt.append_row(0);
    dt.homes[0] = 100;
    dt.transit_capacity[0] = 777;
    dt.goods_stock[0] = 424242;
    auto enc6 = sim::encode_district_snapshot(dt);
    assert(!enc6.empty() && enc6[4] == 7);
    sim::DistrictTable back;
    assert(sim::decode_district_snapshot(
        enc6.data(), enc6.size(), &back));
    assert(back.transit_capacity[0] == 777 &&
           back.goods_stock[0] == 424242);
    auto enc5 = sim::encode_district_snapshot_v5(dt);
    assert(!enc5.empty() && enc5[4] == 5);
    assert(sim::decode_district_snapshot(
        enc5.data(), enc5.size(), &back));
    assert(back.transit_capacity[0] == 0 &&
           back.goods_stock[0] == 0 && back.homes[0] == 100);
    enc6[20] ^= 0xFF;
    assert(!sim::decode_district_snapshot(
        enc6.data(), enc6.size(), &back));
    // Summary riders/crowding from commuters_out split:
    // 425 out, transit 100 -> riders 100, crowding 1000.
    sim::CohortTable t;
    t.append_row(0);
    t.residents[0] = 500;
    sim::DistrictTable d2;
    d2.append_row(0);
    d2.homes[0] = 1000;
    d2.transit_capacity[0] = 100;
    d2.append_row(1);
    d2.jobs[1] = 2000;
    auto sums = sim::district_summaries(t, d2);
    assert(sums[0].commuters_out == 425);
    assert(sums[0].transit_capacity == 100 &&
           sums[0].transit_riders == 100 &&
           sums[0].transit_crowding_milli == 1000);
    // Command build queues kind 11 at cost 55 [GT], lands
    // after 5 build months; demolition salvages 1/4.
    sim::Sim s(7);
    const int64_t treasury0 = s.treasury();
    s.enqueue({1, sim::CommandType::kAddTransitCapacity, 100, 0});
    s.tick();
    assert(s.last_construction().queued == 100 &&
           s.last_construction().spent == 5500);
    assert(s.treasury() == treasury0 - 5500);
    for (int i = 0; i < 3600 * 5; ++i) s.tick();
    assert(s.districts().transit_capacity[0] == 100);
    const int64_t treasury1 = s.treasury();
    s.enqueue({s.tick_count() + 1,
               sim::CommandType::kAddTransitCapacity, -40, 0});
    s.tick();
    assert(s.districts().transit_capacity[0] == 60);
    assert(s.last_construction().refund == 550);  // 40*55/4
    assert(s.treasury() >= treasury1 + 110);
    std::printf("transit slice2 ok riders=100 crowding=1000\n");
  }

  // ADR 0016 slice 3: transit in commute penalty/utility.
  {
    // Exact helper: 415 out over 1 cell, 1000 residents,
    // road capacity 200. No transit: congestion caps 2000,
    // base 220, share 415 -> 91 (ADR 0015 reading).
    // Ample transit: 249 ride, 166 drive, congestion 830,
    // base 103 + crowding 0 -> 42. Scarce transit (249):
    // crowding 1000 adds 25 -> 53. Transit always helps,
    // crowding claws some back.
    sim::CommuterFlow f;
    f.district = 1;
    f.commuters_out = 415;
    f.commuter_cells_out = 415;
    assert(sim::district_commute_penalty_milli(f, 200, 1000) == 91);
    assert(sim::district_commute_penalty_milli(f, 200, 1000, 100000) == 42);
    assert(sim::district_commute_penalty_milli(f, 200, 1000, 249) == 53);
    // A/B twin: homes d0, jobs d1, thin roads; transit 0
    // vs 600 in the home district, 12 months.
    auto city = [](int64_t transit) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = 170;
      dt.green_capacity[0] = 3000;
      dt.power_capacity[0] = 1300;
      dt.water_capacity[0] = 1300;
      dt.transit_capacity[0] = transit;
      dt.append_row(1);
      dt.jobs[1] = 2000;
      dt.power_capacity[1] = 1300;
      dt.water_capacity[1] = 1300;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim roads_only = city(0);
    sim::Sim with_transit = city(600);
    auto r0 = sim::district_summaries(roads_only.cohorts(),
                                      roads_only.districts());
    auto t0 = sim::district_summaries(with_transit.cohorts(),
                                      with_transit.districts());
    assert(r0[0].commuters_out == 425 &&
           t0[0].commuters_out == 425);
    assert(t0[0].transit_riders == 255);
    assert(t0[0].congestion_milli < r0[0].congestion_milli);
    assert(t0[0].utility_milli > r0[0].utility_milli);
    for (int i = 0; i < 3600 * 12; ++i) {
      roads_only.tick();
      with_transit.tick();
    }
    std::printf("transit slice3 cong=%lld/%lld util=%lld/%lld "
                "pop12=%lld/%lld\n",
                (long long)r0[0].congestion_milli,
                (long long)t0[0].congestion_milli,
                (long long)r0[0].utility_milli,
                (long long)t0[0].utility_milli,
                (long long)roads_only.population(),
                (long long)with_transit.population());
    assert(with_transit.population() > roads_only.population());
  }

  // ADR 0016 slice 4: transit fare revenue.
  {
    // Exact: 1000 riders at fare 3 -> 3000, in net and
    // balance; hostile negative riders earn nothing.
    sim::DistrictTable empty;
    auto no_fare = sim::monthly_budget(10000, 0, empty);
    auto fare = sim::monthly_budget(10000, 0, empty, {},
                                     nullptr, 1000);
    assert(no_fare.fare_revenue == 0);
    assert(fare.fare_revenue == 3000);
    assert(fare.net == no_fare.net + 3000);
    assert(fare.balance_after == no_fare.balance_after + 3000);
    assert(sim::monthly_budget(0, 0, empty, {}, nullptr, -50)
               .fare_revenue == 0);
    // Sim wiring: twin from slice 3 (transit 600, riders
    // 255 at founding reading) earns fares in month one;
    // roads-only twin earns none.
    auto city = [](int64_t transit) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = 170;
      dt.green_capacity[0] = 3000;
      dt.power_capacity[0] = 1300;
      dt.water_capacity[0] = 1300;
      dt.transit_capacity[0] = transit;
      dt.append_row(1);
      dt.jobs[1] = 2000;
      dt.power_capacity[1] = 1300;
      dt.water_capacity[1] = 1300;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim roads_only = city(0);
    sim::Sim with_transit = city(600);
    for (int i = 0; i < 3600; ++i) {
      roads_only.tick();
      with_transit.tick();
    }
    assert(roads_only.last_budget().fare_revenue == 0);
    assert(with_transit.last_budget().fare_revenue > 0);
    std::printf("transit slice4 fare=%lld net=%lld/%lld\n",
                (long long)with_transit.last_budget()
                    .fare_revenue,
                (long long)roads_only.last_budget().net,
                (long long)with_transit.last_budget().net);
  }

  // ADR 0017 slice 1: goods supply pure core.
  {
    // Rates (slice 7c): 500 employed (full eligible
    // share) per 1000 residents produces 1200k milli,
    // demands 1000k -- surplus at balance.
    assert(sim::goods_produced_milli(500) == 1200000);
    assert(sim::goods_demand_milli(1000) == 1000000);
    assert(sim::goods_produced_milli(-5) == 0);
    assert(sim::goods_demand_milli(0) == 0);
    // Exact accounting: stock 100 + produced 50 - demand
    // 120 -> consumed 120, stock 30, no shortage.
    auto ok = sim::goods_month(100, 50, 120);
    assert(ok.consumed == 120 && ok.unmet == 0 &&
           ok.stock_after == 30 && ok.shortage_milli == 0);
    // Shortage: demand 300 vs available 150 -> half unmet.
    auto short_ = sim::goods_month(100, 50, 300);
    assert(short_.consumed == 150 && short_.unmet == 150 &&
           short_.stock_after == 0 &&
           short_.shortage_milli == 500);
    // Empty district: no demand, no shortage, stock kept.
    auto empty = sim::goods_month(77, 0, 0);
    assert(empty.stock_after == 77 &&
           empty.shortage_milli == 0);
    // Hostile negatives clamp; cap binds hoarding.
    auto hostile = sim::goods_month(-100, -50, -10);
    assert(hostile.stock_after == 0 && hostile.unmet == 0);
    auto hoard = sim::goods_month(sim::kGoodsStockCap,
                                  sim::kGoodsStockCap, 0);
    assert(hoard.stock_after == sim::kGoodsStockCap);
    // Property: accounting identity over a grid.
    for (int64_t stock = 0; stock <= 5000; stock += 733) {
      for (int64_t prod = 0; prod <= 5000; prod += 389) {
        for (int64_t dem = 0; dem <= 5000; dem += 521) {
          auto m = sim::goods_month(stock, prod, dem);
          assert(m.consumed + m.unmet == dem);
          assert(m.stock_after ==
                 stock + prod - m.consumed);
          assert(m.shortage_milli >= 0 &&
                 m.shortage_milli <= 1000);
        }
      }
    }
    std::printf("goods core ok surplus=1200/1000 shortage=500\n");
  }

  // ADR 0017 slices 2+4: goods stock state + trade.
  // Production at the workplace district, consumption at
  // home; slice 4 then ships surplus to the remote home
  // district, so it no longer starves while stock piles.
  {
    auto city = [](bool local_jobs) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = 3000;
      dt.green_capacity[0] = 3000;
      dt.power_capacity[0] = 3000;
      dt.water_capacity[0] = 3000;
      if (local_jobs) dt.jobs[0] = 600;
      dt.append_row(1);
      if (!local_jobs) dt.jobs[1] = 600;
      dt.power_capacity[1] = 3000;
      dt.water_capacity[1] = 3000;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim local = city(true);
    sim::Sim remote = city(false);
    for (int i = 0; i < 3600; ++i) {
      local.tick();
      remote.tick();
    }
    const auto ls = sim::district_summaries(local.cohorts(),
                                            local.districts());
    const auto rs = sim::district_summaries(remote.cohorts(),
                                            remote.districts());
    std::printf("goods slice2 local stock=%lld short=%lld "
                "remote home stock=%lld short=%lld jobs "
                "stock=%lld\n",
                (long long)ls[0].goods_stock,
                (long long)ls[0].goods_shortage_milli,
                (long long)rs[0].goods_stock,
                (long long)rs[0].goods_shortage_milli,
                (long long)rs[1].goods_stock);
    assert(ls[0].goods_stock > 0);
    // Trade: remote home receives surplus from jobs district.
    assert(rs[0].goods_stock > 0 &&
           rs[0].goods_shortage_milli < 1000);
    assert(rs[1].goods_stock >= 0);
    assert(local.districts().invariants_hold() &&
           remote.districts().invariants_hold());
  }

  // ADR 0017 slice 3: goods shortage drags food need /
  // utility / migration. Exact: food 1000 at full shortage
  // -> 500, at half shortage -> 750. A/B twin identical
  // except preset stock: supplied utility higher at once
  // and population higher after 12 months.
  {
    assert(sim::food_need_with_goods_milli(1000, 1000) == 500);
    assert(sim::food_need_with_goods_milli(1000, 500) == 750);
    assert(sim::food_need_with_goods_milli(1000, 0) == 1000);
    assert(sim::goods_cover_shortage_milli(0, 500) == 1000);
    assert(sim::goods_cover_shortage_milli(250000, 500) == 500);
    assert(sim::goods_cover_shortage_milli(0, 0) == 0);
    auto city = [](int64_t stock) {
      sim::CohortTable cohorts;
      cohorts.append_row(0);
      cohorts.residents[0] = 500;
      sim::DistrictTable dt;
      dt.append_row(0);
      dt.homes[0] = 1000;
      dt.jobs[0] = 600;
      dt.food_capacity[0] = 3000;
      dt.health_capacity[0] = 3000;
      dt.education_capacity[0] = 3000;
      dt.leisure_capacity[0] = 3000;
      dt.safety_capacity[0] = 3000;
      dt.transport_capacity[0] = 3000;
      dt.green_capacity[0] = 3000;
      dt.power_capacity[0] = 3000;
      dt.water_capacity[0] = 3000;
      dt.goods_stock[0] = stock;
      return sim::Sim::restore(11, 0, cohorts, dt, 0, 100,
                               1000, sim::ConstructionQueue{},
                               sim::ZoningTable{});
    };
    sim::Sim supplied = city(20000000);
    sim::Sim starved = city(0);
    const auto ss = sim::district_summaries(supplied.cohorts(),
                                            supplied.districts());
    const auto ts = sim::district_summaries(starved.cohorts(),
                                            starved.districts());
    assert(ss[0].goods_shortage_milli == 0 &&
           ts[0].goods_shortage_milli == 1000);
    assert(ss[0].utility_milli > ts[0].utility_milli);
    for (int i = 0; i < 3600 * 12; ++i) {
      supplied.tick();
      starved.tick();
    }
    std::printf("goods slice3 util=%lld/%lld pop12=%lld/%lld\n",
                (long long)ss[0].utility_milli,
                (long long)ts[0].utility_milli,
                (long long)supplied.population(),
                (long long)starved.population());
    assert(supplied.population() > starved.population());
  }

  // ADR 0017 slice 4: trade pure core. Donor keeps one
  // month reserve (demand), recipient caps at demand,
  // nearest donor ships first, exact conservation.
  {
    using sim::GoodsTradeNode;
    // Recipient d0: 500 residents, stock 0, need 500000.
    // Near donor d1 at (1,0): 0 residents, stock 300000.
    // Far donor d2 at (5,0): 100 residents (reserve
    // 100000), stock 1000000, surplus 900000.
    auto r = sim::goods_trade_month({
        GoodsTradeNode{0, 0, 500, 0, 0},
        GoodsTradeNode{1, 300000, 0, 1, 0},
        GoodsTradeNode{2, 1000000, 100, 5, 0},
    });
    assert(r.applied && r.shipped_milli == 500000);
    assert(r.flows.size() == 2);
    assert(r.flows[0].from_district == 1 &&
           r.flows[0].shipped_milli == 300000);
    assert(r.flows[1].from_district == 2 &&
           r.flows[1].shipped_milli == 200000);
    assert(r.stock_after[0] == 500000);
    assert(r.stock_after[1] == 0);
    assert(r.stock_after[2] == 800000);  // reserve intact
    // No surplus / no need: nothing moves.
    auto idle = sim::goods_trade_month({
        GoodsTradeNode{0, 500000, 500, 0, 0},
        GoodsTradeNode{1, 100000, 100, 1, 0},
    });
    assert(idle.applied && idle.shipped_milli == 0 &&
           idle.stock_after[0] == 500000);
    // Hostile stocks clamp; conservation on clamped total.
    auto hostile = sim::goods_trade_month({
        GoodsTradeNode{0, -50, 500, 0, 0},
        GoodsTradeNode{1, sim::kGoodsStockCap + 50, 0, 1, 0},
    });
    assert(hostile.applied);
    assert(hostile.stock_after[0] == 500000);
    assert(hostile.stock_after[0] + hostile.stock_after[1] ==
           sim::kGoodsStockCap);
    // Property: random nodes, conservation + bounds.
    uint64_t rng = 88172645463325252ULL;
    auto next = [&]() {
      rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
      return rng;
    };
    for (int iter = 0; iter < 200; ++iter) {
      std::vector<GoodsTradeNode> nodes;
      int64_t total_before = 0;
      for (int i = 0; i < 8; ++i) {
        GoodsTradeNode n;
        n.district = i;
        n.stock = static_cast<int64_t>(next() % 2000000);
        n.residents = static_cast<int64_t>(next() % 1000);
        n.grid_x = static_cast<int32_t>(next() % 5);
        n.grid_y = static_cast<int32_t>(next() % 5);
        total_before += n.stock;
        nodes.push_back(n);
      }
      auto out = sim::goods_trade_month(nodes);
      int64_t total_after = 0;
      for (size_t i = 0; i < nodes.size(); ++i) {
        total_after += out.stock_after[i];
        const int64_t demand =
            sim::goods_demand_milli(nodes[i].residents);
        // Donors keep reserve; recipients cap at demand:
        // after stock is between min(before,demand) and
        // max(before,demand) is implied; assert no
        // overshoot past demand from below.
        if (nodes[i].stock < demand)
          assert(out.stock_after[i] <= demand);
        if (nodes[i].stock > demand)
          assert(out.stock_after[i] >= demand);
        assert(out.stock_after[i] >= 0);
      }
      assert(total_after == total_before);
    }
    std::printf("goods slice4 trade shipped=500000 near-first\n");
  }

  // ADR 0018 slice 1: player tool -> command mapping.
  {
    using sim::PlayerTool;
    auto homes = sim::make_player_command(
        PlayerTool::kBuildHomes, 2, 500, 99);
    assert(homes && homes->type == sim::CommandType::kBuildHomes &&
           homes->amount == 500 && homes->district == 2 &&
           homes->tick == 99);
    auto demo = sim::make_player_command(
        PlayerTool::kDemolishJobs, 0, 50, 1);
    assert(demo && demo->type == sim::CommandType::kAddJobs &&
           demo->amount == -50);
    auto zone = sim::make_player_command(
        PlayerTool::kZoneCivic, 1, 0, 1);
    assert(zone && zone->amount == 0);  // dezone to 0 valid
    // Fail closed: negative district, zero/oversized build,
    // out-of-range tax, unknown tool value.
    assert(!sim::make_player_command(PlayerTool::kBuildHomes,
                                     -1, 10, 1));
    assert(!sim::make_player_command(PlayerTool::kBuildHomes,
                                     0, 0, 1));
    assert(!sim::make_player_command(
        PlayerTool::kBuildHomes, 0, sim::kMaxToolUnits + 1, 1));
    assert(!sim::make_player_command(PlayerTool::kSetIncomeTax,
                                     0, 1001, 1));
    assert(sim::make_player_command(PlayerTool::kSetIncomeTax,
                                    0, 1000, 1));
    assert(!sim::make_player_command(
        static_cast<PlayerTool>(999), 0, 10, 1));
    // Every build tool maps to a distinct command type.
    const PlayerTool builds[] = {
        PlayerTool::kBuildHomes, PlayerTool::kBuildJobs,
        PlayerTool::kBuildFood, PlayerTool::kBuildHealth,
        PlayerTool::kBuildEducation, PlayerTool::kBuildLeisure,
        PlayerTool::kBuildSafety, PlayerTool::kBuildTransport,
        PlayerTool::kBuildGreen, PlayerTool::kBuildPower,
        PlayerTool::kBuildWater, PlayerTool::kBuildTransit};
    bool seen[64] = {};
    for (PlayerTool t : builds) {
      auto c = sim::make_player_command(t, 0, 10, 1);
      assert(c);
      const auto idx = static_cast<uint32_t>(c->type);
      assert(idx < 64 && !seen[idx]);
      seen[idx] = true;
    }
    // Maintenance split: exact sum, remainder earliest.
    auto maint = sim::maintain_service_commands(3, 100, 7);
    assert(maint.size() == 7);
    int64_t sum = 0;
    for (const auto& c : maint) {
      sum += c.amount;
      assert(c.district == 3 && c.tick == 7);
    }
    assert(sum == 100 && maint[0].amount == 15 &&
           maint[6].amount == 14);
    assert(sim::maintain_service_commands(-1, 100, 7).empty());
    assert(sim::maintain_service_commands(0, 0, 7).empty());
    // ADR 0021 slice 3a: placement cell only on builds.
    auto placed = sim::make_player_command(
        PlayerTool::kBuildHealth, 1, 10, 5, 3, 63);
    assert(placed && placed->cell_x == 3 && placed->cell_z == 63);
    assert(homes->cell_x == -1 && homes->cell_z == -1);
    assert(!sim::make_player_command(PlayerTool::kBuildHomes,
                                     0, 10, 1, 64, 0));
    assert(!sim::make_player_command(PlayerTool::kBuildHomes,
                                     0, 10, 1, 3, -1));
    auto demo_cell_cmd = sim::make_player_command(
        PlayerTool::kDemolishHomes, 0, 10, 1, 3, 3);
    assert(demo_cell_cmd && demo_cell_cmd->amount == -10 &&
           demo_cell_cmd->cell_x == 3);
    assert(!sim::make_player_command(PlayerTool::kZoneCivic,
                                     0, 10, 1, 3, 3));
    assert(!sim::make_player_command(PlayerTool::kSetIncomeTax,
                                     0, 10, 1, 3, 3));
    // ADR 0023 slice 3b: road drag mapping, fail closed.
    auto pave = sim::make_road_command(
        PlayerTool::kPaveRoad, 1, 2, 3, 5, 5, 9);
    assert(pave && pave->type == sim::CommandType::kPaveRoad &&
           pave->amount == sim::pack_road_segment(2, 3, 5, 5) &&
           pave->district == 1 && pave->tick == 9);
    auto unpave = sim::make_road_command(
        PlayerTool::kDemolishRoad, 0, 4, 6, 4, 6, 9);
    assert(unpave &&
           unpave->type == sim::CommandType::kDemolishRoad &&
           unpave->amount == 4 + 64 * 6);
    assert(!sim::make_road_command(PlayerTool::kPaveRoad, 0,
                                   0, 0, 64, 0, 1));
    assert(!sim::make_road_command(PlayerTool::kPaveRoad, -1,
                                   0, 0, 1, 1, 1));
    assert(!sim::make_road_command(
        PlayerTool::kDemolishRoad, 0, 1, 1, 2, 1, 1));
    assert(!sim::make_road_command(PlayerTool::kBuildHomes,
                                   0, 0, 0, 1, 1, 1));
    assert(!sim::make_player_command(PlayerTool::kPaveRoad,
                                     0, 10, 1));
    std::printf("player tools ok builds=12 maint=100/7\n");
  }

  // ADR 0018 slice 2 core: staging queue validation,
  // maintenance fan-out, drain stamps next tick, bounded.
  {
    sim::PlayerCommandQueue q;
    assert(q.push_tool(sim::PlayerTool::kBuildHomes, 0, 100));
    assert(!q.push_tool(sim::PlayerTool::kBuildHomes, 0, 0));
    assert(!q.push_tool(static_cast<sim::PlayerTool>(42),
                        0, 10));
    assert(q.push_tool(sim::PlayerTool::kMaintainServices,
                       1, 70));
    assert(q.size() == 8);  // 1 build + 7 maintenance
    sim::Sim sim(5);
    assert(q.drain_into(sim, 1) == 8);
    assert(q.size() == 0);
    sim.tick();  // commands land, no crash, homes queue
    assert(sim.population() >= 0);
    // Bounded: capacity rejects beyond 256 staged.
    sim::PlayerCommandQueue full;
    for (size_t i = 0; i < sim::PlayerCommandQueue::kCapacity;
         ++i)
      assert(full.push_tool(sim::PlayerTool::kBuildJobs, 0, 1));
    assert(!full.push_tool(sim::PlayerTool::kBuildJobs, 0, 1));
    // Concurrent producers: 4 threads x 50 pushes all land
    // exactly once (TSan-checked in CI host job subset).
    sim::PlayerCommandQueue shared;
    {
      std::vector<std::thread> threads;
      for (int t = 0; t < 4; ++t)
        threads.emplace_back([&shared]() {
          for (int i = 0; i < 50; ++i)
            assert(shared.push_tool(
                sim::PlayerTool::kBuildHomes, 0, 1));
        });
      for (auto& th : threads) th.join();
    }
    assert(shared.size() == 200);
    // ADR 0021 slice 3b: cell rides through the queue;
    // non-build/maintain with a cell fails closed.
    sim::PlayerCommandQueue placed_q;
    assert(placed_q.push_tool(sim::PlayerTool::kBuildHomes,
                              0, 10, 5, 7));
    assert(!placed_q.push_tool(
        sim::PlayerTool::kMaintainServices, 0, 70, 5, 7));
    assert(!placed_q.push_tool(sim::PlayerTool::kZoneCivic,
                               0, 10, 5, 7));
    assert(placed_q.size() == 1);
    sim::Sim placed_sim(5);
    assert(placed_q.drain_into(placed_sim, 1) == 1);
    placed_sim.tick();
    assert(placed_sim.placement().reserved(0, 5, 7));
    // Road drag rides the queue and paves on drain.
    sim::PlayerCommandQueue road_q;
    assert(road_q.push_road(sim::PlayerTool::kPaveRoad, 0, 1,
                            1, 4, 1));
    assert(!road_q.push_road(sim::PlayerTool::kPaveRoad, 0, 1,
                             1, 99, 1));
    sim::Sim road_sim(5);
    assert(road_q.drain_into(road_sim, 1) == 1);
    road_sim.tick();
    assert(road_sim.roads().is_road(0, 2, 1));
    // ADR 0024 slice 3: clear drops staged tools exactly.
    sim::PlayerCommandQueue reset_q;
    assert(reset_q.push_tool(sim::PlayerTool::kBuildHomes,
                             0, 10));
    assert(reset_q.push_road(sim::PlayerTool::kPaveRoad, 0,
                             1, 1, 4, 1));
    assert(reset_q.clear() == 2);
    assert(reset_q.size() == 0);
    assert(reset_q.clear() == 0);
    std::printf("player queue ok staged=8 cap=256 threads=200\n");
  }

  // ADR 0018 slice 4 core: game clock speeds, pause,
  // thermal halving, anti-spiral cap, determinism.
  {
    sim::GameClock clock;
    // 60 frames of 16667us at 1x = 60 ticks (1 game sec).
    int64_t ticks = 0;
    for (int i = 0; i < 60; ++i) ticks += clock.advance(16667);
    assert(ticks == 60 && clock.total_ticks() == 60);
    clock.set_speed(sim::GameSpeed::kPaused);
    assert(clock.advance(1000000) == 0);
    clock.set_speed(sim::GameSpeed::kFast);
    assert(clock.advance(16667) == 2);
    clock.set_thermal_severe(true);
    assert(clock.advance(16667) == 1);  // 2x halved to 1x
    clock.set_thermal_severe(false);
    clock.set_speed(sim::GameSpeed::kNormal);
    // Stall: 60 s frame caps at 240 ticks, backlog dropped.
    const int64_t before_dropped = clock.dropped_ticks();
    assert(clock.advance(60000000) ==
           sim::GameClock::kMaxTicksPerFrame);
    assert(clock.dropped_ticks() > before_dropped);
    // Hostile frame times clamp, never negative ticks.
    assert(clock.advance(-5000) >= 0);
    // Determinism: same frame sequence, same totals.
    sim::GameClock a, b;
    for (int i = 0; i < 500; ++i) {
      const int64_t frame = 8000 + (i * 37) % 20000;
      assert(a.advance(frame) == b.advance(frame));
    }
    assert(a.total_ticks() == b.total_ticks());
    std::printf("game clock ok 60f=60t cap=240\n");
  }

  // ADR 0018 slice 3 core: tool palette selection, amount
  // steps, district bounds, labels, apply counters.
  {
    // Every palette entry validates at its default amount
    // and at every amount step (UI can never stage junk).
    sim::ToolPalette pal(2);
    pal.set_city_state(1000, 50000);  // expansion unlocked
    assert(sim::kPaletteEntryCount == 20);
    for (size_t i = 0; i < sim::kPaletteEntryCount; ++i) {
      pal.select(i);
      assert(!pal.selected().label_en.empty());
      assert(!pal.selected().label_vi.empty());
      for (int s = 0; s < 5; ++s) {
        sim::PlayerCommandQueue q;
        assert(pal.apply(q));
        pal.cycle_amount(1);
      }
    }
    // Middle step equals the entry default exactly.
    pal.select(0);
    assert(pal.amount() == 100);  // homes default, step 100
    pal.cycle_amount(1);
    assert(pal.amount() == 500);
    pal.cycle_amount(-2);
    assert(pal.amount() == 50);
    // Tool/district cycling wraps both ways, never escapes.
    pal.cycle_tool(-1);
    assert(pal.selected_index() ==
           sim::kPaletteEntryCount - 1);
    pal.cycle_tool(1);
    assert(pal.selected_index() == 0);
    pal.select(999);  // hostile index ignored
    assert(pal.selected_index() == 0);
    pal.cycle_district(1);
    assert(pal.district() == 1);
    pal.cycle_district(1);
    assert(pal.district() == 0);  // wraps at count 2
    pal.cycle_district(-1);
    assert(pal.district() == 1);
    // Shrinking district count clamps selection; hostile
    // counts clamp to 1.
    pal.set_district_count(1);
    assert(pal.district() == 0);
    sim::ToolPalette hostile(0);
    assert(hostile.district_count() == 1 &&
           hostile.district() == 0);
    // Apply counters: full queue rejects and counts.
    sim::PlayerCommandQueue full;
    for (size_t i = 0; i < sim::PlayerCommandQueue::kCapacity;
         ++i)
      assert(full.push_tool(sim::PlayerTool::kBuildJobs, 0, 1));
    const int64_t applied_before = pal.applied_count();
    assert(!pal.apply(full));
    assert(pal.applied_count() == applied_before);
    assert(pal.rejected_count() == 1);
    // Expansion entry gates on quote: locked below pop
    // gate or when unaffordable, stages district=count/0.
    {
      sim::ToolPalette ep(2);
      ep.select(sim::kPaletteEntryCount - 2);
      assert(ep.selected().tool ==
             sim::PlayerTool::kFoundDistrict);
      sim::PlayerCommandQueue q;
      assert(!ep.selected_enabled());
      assert(!ep.apply(q) && q.size() == 0);
      ep.set_city_state(1000, 49999);
      assert(!ep.selected_enabled());
      ep.set_city_state(1000, 50000);
      assert(ep.selected_enabled());
      assert(ep.expansion().next_district == 2);
      assert(ep.apply(q) && q.size() == 1);
      sim::Sim sink(42);
      assert(q.drain_into(sink, 7) == 1);
      assert(q.size() == 0);
    }
    std::printf("tool palette ok entries=20 steps=5\n");
  }

  // ADR 0021 slice 2b: placed build reserves its cell,
  // second placement on it fails closed with no spend,
  // completion marks occupied, cancel frees reservation.
  {
    sim::Sim placed(42);
    const int64_t treasury0 = placed.treasury();
    sim::Command build{1, sim::CommandType::kBuildHomes,
                       100, 0, 3, 4};
    placed.enqueue(build);
    placed.tick();
    assert(placed.placement().reserved(0, 3, 4));
    assert(!placed.placement().occupied(0, 3, 4));
    assert(placed.queued_units() == 100);
    assert(placed.treasury() == treasury0 - 2000);
    // Same cell again: rejected, no spend, no queue growth.
    placed.enqueue(build);
    placed.tick();
    assert(placed.last_construction().queued == 0);
    assert(placed.queued_units() == 100);
    assert(placed.treasury() == treasury0 - 2000);
    // Invalid cell fails closed too.
    sim::Command bad{3, sim::CommandType::kBuildHomes,
                     100, 0, 64, 0};
    placed.enqueue(bad);
    placed.tick();
    assert(placed.queued_units() == 100);
    assert(placed.treasury() == treasury0 - 2000);
    // Two monthly advances finish homes (build_months 2).
    while (placed.tick_count() < 7200) placed.tick();
    assert(placed.homes() == 100);
    assert(placed.placement().occupied(0, 3, 4));
    assert(!placed.placement().reserved(0, 3, 4));
    assert(placed.placement().total_occupied() == 1);
    // Occupied cell rejects a new placement.
    sim::Command again{7201, sim::CommandType::kAddJobs,
                       50, 0, 3, 4};
    placed.enqueue(again);
    placed.tick();
    assert(placed.last_construction().queued == 0);
    assert(placed.queued_units() == 0);
    // Cancel frees the reservation for reuse.
    sim::Sim cancelled(7);
    sim::Command b2{1, sim::CommandType::kBuildHomes,
                    100, 0, 10, 11};
    cancelled.enqueue(b2);
    cancelled.tick();
    assert(cancelled.placement().reserved(0, 10, 11));
    const uint64_t row_id =
        cancelled.construction_queue().rows[0].id;
    sim::Command cancel{2, sim::CommandType::kCancelConstruction,
                        static_cast<int64_t>(row_id), 0};
    cancelled.enqueue(cancel);
    cancelled.tick();
    assert(!cancelled.placement().reserved(0, 10, 11));
    assert(cancelled.placement().total_reserved() == 0);
    assert(cancelled.queued_units() == 0);
    // Unplaced district-wide build leaves grid empty.
    sim::Sim plain(9);
    sim::Command b3{1, sim::CommandType::kBuildHomes,
                    100, 0};
    plain.enqueue(b3);
    plain.tick();
    assert(plain.queued_units() == 100);
    assert(plain.placement().district_count() == 0);
    // Demolish-at-cell frees the occupied cell; a placed
    // demolition on a free cell fails closed (no change).
    sim::Command demo_free{7202, sim::CommandType::kBuildHomes,
                           -50, 0, 9, 9};
    placed.enqueue(demo_free);
    placed.tick();
    assert(placed.homes() == 100);
    assert(placed.placement().occupied(0, 3, 4));
    sim::Command demo_cell{7203, sim::CommandType::kBuildHomes,
                           -100, 0, 3, 4};
    placed.enqueue(demo_cell);
    placed.tick();
    assert(placed.homes() == 0);
    assert(!placed.placement().occupied(0, 3, 4));
    assert(placed.placement().total_occupied() == 0);
    std::printf("placement wiring ok reserved->occupied "
                "cancel/demolish-frees fail-closed\n");
  }

  // ADR 0022 slice 1: deterministic cell allocator.
  {
    sim::PlacementGrid ag(2);
    auto a1 = sim::find_free_anchor(ag, 0, 2, 2, 42);
    auto a2 = sim::find_free_anchor(ag, 0, 2, 2, 42);
    assert(a1 && a2 && a1->local_x == a2->local_x &&
           a1->local_z == a2->local_z);
    assert(a1->local_x <= 62 && a1->local_z <= 62);
    assert(ag.total_reserved() == 0);  // pure query
    // Reserved anchor is never re-offered; next claim moves.
    assert(ag.reserve_rect(0, a1->local_x, a1->local_z, 2, 2));
    auto a3 = sim::find_free_anchor(ag, 0, 2, 2, 42);
    assert(a3 && (a3->local_x != a1->local_x ||
                  a3->local_z != a1->local_z));
    assert(ag.can_reserve_rect(0, a3->local_x, a3->local_z,
                               2, 2));
    // Different seed scatters elsewhere (some seed differs).
    bool scattered = false;
    for (uint64_t s = 0; s < 32; ++s) {
      auto ax = sim::find_free_anchor(ag, 1, 1, 1, s);
      assert(ax);
      if (s > 0 && (ax->local_x !=
                        sim::find_free_anchor(ag, 1, 1, 1, 0)
                            ->local_x ||
                    ax->local_z !=
                        sim::find_free_anchor(ag, 1, 1, 1, 0)
                            ->local_z))
        scattered = true;
    }
    assert(scattered);
    // Hostile sizes / district fail closed.
    assert(!sim::find_free_anchor(ag, 0, 0, 2, 1));
    assert(!sim::find_free_anchor(ag, 0, 9, 1, 1));
    assert(!sim::find_free_anchor(ag, 5, 1, 1, 1));
    assert(!sim::find_free_anchor(ag, -1, 1, 1, 1));
    // Full district -> nullopt (8x8 tiles cover 64x64).
    sim::PlacementGrid full(1);
    for (int64_t z = 0; z < 64; z += 8)
      for (int64_t x = 0; x < 64; x += 8)
        assert(full.reserve_rect(0, x, z, 8, 8));
    assert(!sim::find_free_anchor(full, 0, 1, 1, 7));
    std::printf("cell allocator ok deterministic scatter "
                "full=nullopt\n");
  }


  // ADR 0023 slice 4: frontage-preferring claim anchor.
  {
    sim::PlacementGrid bg(1);
    sim::RoadGrid rg(1);
    // No roads: identical to plain scatter (fallback).
    auto plain = sim::find_free_anchor(bg, 0, 1, 1, 42);
    auto front = sim::find_frontage_anchor(bg, rg, 0, 1, 1, 42);
    assert(plain && front &&
           plain->local_x == front->local_x &&
           plain->local_z == front->local_z);
    // Pave a road row z=10; every claim must have
    // frontage (z=9 or z=11) and never sit on the road,
    // across seeds and successive reservations.
    assert(rg.add_segment(bg, 0, 0, 10, 63, 10));
    for (uint64_t seed = 0; seed < 16; ++seed) {
      auto a = sim::find_frontage_anchor(bg, rg, 0, 1, 1, seed);
      assert(a && (a->local_z == 9 || a->local_z == 11));
      assert(!rg.is_road(0, a->local_x, a->local_z));
      assert(rg.has_frontage(0, a->local_x, a->local_z, 1, 1));
    }
    // 2x2 footprint: frontage rect, no road cell inside.
    auto big = sim::find_frontage_anchor(bg, rg, 0, 2, 2, 7);
    assert(big && (big->local_z == 8 || big->local_z == 11));
    for (int64_t dz = 0; dz < 2; ++dz)
      for (int64_t dx = 0; dx < 2; ++dx)
        assert(!rg.is_road(0, big->local_x + dx,
                           big->local_z + dz));
    // Frontage exhausted (reserve both rows): falls back
    // to scatter instead of stalling, still off-road.
    sim::PlacementGrid bg2(1);
    for (int64_t x = 0; x < 64; ++x) {
      assert(bg2.reserve_rect(0, x, 9, 1, 1));
      assert(bg2.reserve_rect(0, x, 11, 1, 1));
    }
    auto fb = sim::find_frontage_anchor(bg2, rg, 0, 1, 1, 3);
    assert(fb && fb->local_z != 10 && fb->local_z != 9 &&
           fb->local_z != 11);
    // Hostile / mismatched district counts fail closed.
    assert(!sim::find_frontage_anchor(bg, rg, 0, 0, 1, 1));
    assert(!sim::find_frontage_anchor(bg, rg, 1, 1, 1, 1));
    sim::RoadGrid rg0(0);
    assert(!sim::find_frontage_anchor(bg, rg0, 0, 1, 1, 1));
    std::printf("frontage anchor ok prefer/fallback/"
                "off-road\n");
  }

  // ADR 0023 slice 4b: road access factor exact bounds.
  {
    assert(sim::road_access_factor_milli(0, 0) == 700);
    assert(sim::road_access_factor_milli(-5, 99) == 700);
    assert(sim::road_access_factor_milli(128, 128) == 1150);
    assert(sim::road_access_factor_milli(10000, 10000) == 1150);
    // Fragmented network earns less than connected twin.
    assert(sim::road_access_factor_milli(128, 64) == 1075);
    assert(sim::road_access_factor_milli(128, 64) <
           sim::road_access_factor_milli(128, 128));
    // Largest component from real grid.
    sim::PlacementGrid bg(1);
    sim::RoadGrid rg(1);
    assert(rg.add_segment(bg, 0, 0, 10, 63, 10));
    assert(rg.add_segment(bg, 0, 0, 20, 9, 20));
    assert(rg.road_count(0) == 74);
    assert(rg.largest_component_cells(0) == 64);
    assert(rg.largest_component_cells(9) == 0);
    assert(rg.touches_edge(0));
    assert(!rg.touches_edge(9));
    // Wiring A/B: identical zoned twins, roaded develops
    // strictly more in month 1.
    auto twin = [](bool pave) {
      sim::Sim s(7);
      s.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
      s.enqueue({1, sim::CommandType::kZoneResidential,
                 10000, 0});
      if (pave) {
        s.enqueue({1, sim::CommandType::kPaveRoad,
                   sim::pack_road_segment(0, 32, 63, 32), 0});
        s.enqueue({1, sim::CommandType::kPaveRoad,
                   sim::pack_road_segment(32, 0, 32, 63), 0});
      }
      for (int i = 0; i < 3600; ++i) s.tick();
      return s.queued_units();
    };
    const int64_t bare_q = twin(false);
    const int64_t road_q = twin(true);
    assert(bare_q > 0 && road_q > bare_q);
    std::printf("road access ok factor 700..1150 largest=64 "
                "queued bare=%lld roaded=%lld\n",
                (long long)bare_q, (long long)road_q);
  }

  // ADR 0023 slice 4c: edge-connection migration bonus.
  {
    assert(sim::edge_connection_bonus_milli(false, 128, 128) == 0);
    assert(sim::edge_connection_bonus_milli(true, 0, 0) == 0);
    assert(sim::edge_connection_bonus_milli(true, -3, 99) == 0);
    assert(sim::edge_connection_bonus_milli(true, 128, 128) == 40);
    assert(sim::edge_connection_bonus_milli(true, 128, 64) == 20);
    assert(sim::edge_connection_bonus_milli(true, 1, 1) == 0);
    // Wiring A/B: identical towns, edge-cross roads vs
    // same-length interior cross; edge town attracts at
    // least as many, strictly more over 12 months.
    auto town = [](bool edge) {
      sim::Sim s(11);
      s.enqueue({1, sim::CommandType::kBuildHomes, 3000, 0});
      s.enqueue({1, sim::CommandType::kAddJobs, 1000, 0});
      s.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
      if (edge) {
        s.enqueue({1, sim::CommandType::kPaveRoad,
                   sim::pack_road_segment(0, 32, 63, 32), 0});
        s.enqueue({1, sim::CommandType::kPaveRoad,
                   sim::pack_road_segment(32, 0, 32, 63), 0});
      } else {
        s.enqueue({1, sim::CommandType::kPaveRoad,
                   sim::pack_road_segment(10, 32, 53, 32), 0});
        s.enqueue({1, sim::CommandType::kPaveRoad,
                   sim::pack_road_segment(32, 10, 32, 53), 0});
      }
      for (int i = 0; i < 3600 * 12; ++i) s.tick();
      return s.population();
    };
    const int64_t interior_pop = town(false);
    const int64_t edge_pop = town(true);
    assert(edge_pop > interior_pop);
    std::printf("edge bonus ok 0..40 pop interior=%lld "
                "edge=%lld\n",
                (long long)interior_pop, (long long)edge_pop);
  }

  // ADR 0023 slice 4d: road_reading HUD numbers match
  // the rules (same access/edge the sim applies).
  {
    sim::PlacementGrid bg(2);
    sim::RoadGrid rg(2);
    auto empty = sim::road_reading(rg, 1);
    assert(empty.cells == 0 && empty.components == 0 &&
           empty.access_milli == 700 &&
           empty.edge_bonus_milli == 0);
    const auto pave1 = rg.add_segment(bg, 0, 0, 32, 63, 32);
    assert(pave1);
    const auto pave2 = rg.add_segment(bg, 0, 32, 0, 32, 63);
    assert(pave2);
    auto cross = sim::road_reading(rg, 0);
    assert(cross.cells == 127 && cross.components == 1);
    assert(cross.access_milli == 1145);
    assert(cross.edge_bonus_milli == 39);
    // Interior network: access without edge bonus.
    sim::PlacementGrid bg2(1);
    sim::RoadGrid rg2(1);
    const auto pave3 = rg2.add_segment(bg2, 0, 10, 32, 53, 32);
    assert(pave3);
    const auto pave4 = rg2.add_segment(bg2, 0, 32, 10, 32, 53);
    assert(pave4);
    auto inner = sim::road_reading(rg2, 0);
    assert(inner.cells == 87 && inner.components == 1);
    assert(inner.access_milli == 1004);
    assert(inner.edge_bonus_milli == 0);
    // Hostile district reads as no roads.
    for (int64_t d : {-1, 2, 999}) {
      auto bad = sim::road_reading(rg, d);
      assert(bad.cells == 0 && bad.access_milli == 700 &&
             bad.edge_bonus_milli == 0);
    }
    std::printf("road reading ok cross access=%lld "
                "edge=%lld inner access=%lld\n",
                (long long)cross.access_milli,
                (long long)cross.edge_bonus_milli,
                (long long)inner.access_milli);
  }

  // ADR 0022 slice 2: zoning development claims cells.
  // Cap 8 claims/district/month, one unit per claimed
  // cell, round-robin across kinds; the rest stays
  // district-wide; total queued conserved; a claimed
  // cell blocks manual placement; snapshot round-trip
  // mid-queue hash-equal; full grid still develops
  // unplaced.
  {
    sim::Sim zc(7);
    zc.enqueue({1, sim::CommandType::kAddResidents, 500, 0});
    zc.enqueue({1, sim::CommandType::kZoneResidential,
                10000, 0});
    zc.enqueue({1, sim::CommandType::kZoneCommercial,
                5000, 0});
    zc.enqueue({1, sim::CommandType::kZoneCivic, 7000, 0});
    for (int i = 0; i < 3600; ++i) zc.tick();  // month 1
    int64_t placed_rows = 0, unplaced_units = 0;
    int64_t reserved_expect = 0;
    bool kind_seen[9] = {};
    int64_t claim_x = -1, claim_z = -1;
    for (const auto& r : zc.construction_queue().rows) {
      if (r.cell_x >= 0) {
        ++placed_rows;
        assert(r.units_total == 1);
        assert(r.auto_built);  // zoning claim ownership
        assert(r.kind >= 0 && r.kind < 9);
        kind_seen[r.kind] = true;
        const auto fp = sim::footprint_for_kind(r.kind);
        assert(fp);
        reserved_expect += fp->cells();
        assert(zc.placement().rect_reserved(
            0, r.cell_x, r.cell_z, fp->width, fp->depth));
        if (claim_x < 0) {
          claim_x = r.cell_x;
          claim_z = r.cell_z;
        }
      } else {
        unplaced_units += r.units_total - r.units_done;
      }
    }
    assert(placed_rows == sim::kZoningCellClaimsPerMonth);
    assert(unplaced_units > 0);  // beyond cap district-wide
    assert(zc.queued_units() ==
           placed_rows + unplaced_units);
    assert(zc.placement().total_reserved() ==
           reserved_expect);
    assert(zc.placement().reserved_count(0) ==
           reserved_expect);
    assert(zc.placement().occupied_count(0) == 0);
    assert(zc.placement().reserved_count(9) == 0);
    assert(zc.placement().reserved_count(-1) == 0);
    // Round-robin: homes, jobs and a civic kind all claim.
    assert(kind_seen[0] && kind_seen[1] &&
           (kind_seen[2] || kind_seen[3]));
    // Manual placement on a claimed cell fails closed.
    const int64_t treasury_before = zc.treasury();
    const int64_t queued_before = zc.queued_units();
    zc.enqueue({3601, sim::CommandType::kBuildHomes, 10, 0,
                static_cast<int32_t>(claim_x),
                static_cast<int32_t>(claim_z)});
    zc.tick();
    assert(zc.treasury() == treasury_before);
    assert(zc.queued_units() == queued_before);
    // Snapshot v17 round-trip mid-queue hash-equal.
    auto bytes = sim::encode_snapshot(
        sim::snapshot_of(zc, zc.seed()));
    assert(!bytes.empty());
    sim::Snapshot back;
    assert(sim::decode_snapshot(bytes.data(), bytes.size(),
                                &back));
    assert(back.state_hash == zc.state_hash());
    for (const auto& r : back.construction.rows)
      if (r.cell_x >= 0) assert(r.auto_built);
    // Full grid: development still enqueues, all unplaced.
    sim::PlacementGrid full_grid(1);
    for (int64_t gz = 0; gz < 64; gz += 8)
      for (int64_t gx = 0; gx < 64; gx += 8)
        assert(full_grid.reserve_rect(0, gx, gz, 8, 8));
    sim::DistrictTable fdistricts;
    fdistricts.append_row(0);
    sim::ZoningTable fzoning;
    fzoning.rows.push_back({0, {10000, 0, 0}});
    sim::Sim fz = sim::Sim::restore(
        7, 0, sim::CohortTable{}, fdistricts, 500000, 100,
        1000, sim::ConstructionQueue{}, fzoning, full_grid);
    for (int i = 0; i < 3600; ++i) fz.tick();
    assert(fz.queued_units() > 0);
    for (const auto& r : fz.construction_queue().rows)
      assert(r.cell_x < 0 && r.cell_z < 0);
    std::printf("zoning cell claims ok placed=%lld "
                "unplaced=%lld reserved=%lld\n",
                (long long)placed_rows,
                (long long)unplaced_units,
                (long long)reserved_expect);
  }

  // ADR 0021 slice 5b: placed service reserves its 2x2
  // footprint atomically; partial overlap / district edge
  // fail closed with no spend; completion occupies all 4
  // cells; cancel releases all 4; demolish-at-cell needs
  // and frees the whole rect.
  {
    sim::Sim svc(11);
    const int64_t treasury0 = svc.treasury();
    svc.enqueue({1, sim::CommandType::kAddFoodCapacity, 10, 0,
                 20, 20});
    svc.tick();
    assert(svc.placement().total_reserved() == 4);
    assert(svc.placement().reserved(0, 21, 21));
    assert(svc.placement().rect_reserved(0, 20, 20, 2, 2));
    const int64_t treasury1 = svc.treasury();
    assert(treasury1 < treasury0);
    // Partial overlap (anchor free, rect hits reserved).
    svc.enqueue({2, sim::CommandType::kAddFoodCapacity, 10, 0,
                 19, 20});
    svc.tick();
    assert(svc.last_construction().queued == 0);
    assert(svc.treasury() == treasury1);
    assert(svc.placement().total_reserved() == 4);
    // Edge: 2x2 anchored at x=63 leaves the district.
    svc.enqueue({3, sim::CommandType::kAddFoodCapacity, 10, 0,
                 63, 30});
    svc.tick();
    assert(svc.last_construction().queued == 0);
    assert(svc.treasury() == treasury1);
    // Food build_months=2: two monthly advances occupy 4.
    while (svc.tick_count() < 7200) svc.tick();
    assert(svc.placement().total_reserved() == 0);
    assert(svc.placement().total_occupied() == 4);
    assert(svc.placement().rect_occupied(0, 20, 20, 2, 2));
    // Wrong-anchor demolish (rect only partly occupied).
    const int64_t food0 = svc.services().food_capacity;
    assert(food0 > 0);
    svc.enqueue({7201, sim::CommandType::kAddFoodCapacity,
                 -10, 0, 19, 20});
    svc.tick();
    assert(svc.services().food_capacity == food0);
    assert(svc.placement().total_occupied() == 4);
    // Correct anchor demolishes and frees all 4 cells.
    svc.enqueue({7202, sim::CommandType::kAddFoodCapacity,
                 -10, 0, 20, 20});
    svc.tick();
    assert(svc.services().food_capacity == food0 - 10);
    assert(svc.placement().total_occupied() == 0);
    // Cancel releases the whole reserved rect for reuse.
    sim::Sim svc_cancel(12);
    svc_cancel.enqueue({1, sim::CommandType::kAddPowerCapacity,
                        10, 0, 30, 30});
    svc_cancel.tick();
    assert(svc_cancel.placement().total_reserved() == 4);
    const uint64_t row_id =
        svc_cancel.construction_queue().rows[0].id;
    svc_cancel.enqueue({2, sim::CommandType::kCancelConstruction,
                        static_cast<int64_t>(row_id), 0});
    svc_cancel.tick();
    assert(svc_cancel.placement().total_reserved() == 0);
    svc_cancel.enqueue({3, sim::CommandType::kAddPowerCapacity,
                        10, 0, 30, 30});
    svc_cancel.tick();
    assert(svc_cancel.placement().total_reserved() == 4);
    std::printf("footprint wiring ok 2x2 reserve/complete/"
                "cancel/demolish fail-closed\n");
  }
  // ADR 0022 slice 4a: placed-building registry core.
  // Abandonment selects auto-built entries of the right
  // district/use, newest first, capped at units; player
  // entries and utilities are never selected; hostile
  // input selects nothing.
  {
    std::vector<sim::PlacedBuilding> reg = {
        {0, 0, 1, 1, 100, true},    // homes auto, older
        {0, 0, 2, 2, 300, true},    // homes auto, newest
        {0, 0, 3, 3, 400, false},   // homes player: immune
        {0, 1, 4, 4, 500, true},    // jobs auto
        {0, 3, 5, 5, 200, true},    // civic auto (2x2)
        {0, 9, 8, 8, 600, true},    // utility: not zoned
        {1, 0, 1, 1, 700, true},    // other district
        {0, 0, 63, 63, 800, true},  // 1x1 edge: valid
        {0, 3, 63, 10, 900, true},  // 2x2 past edge: invalid
    };
    assert(sim::placed_building_valid(reg[7], 2));
    assert(!sim::placed_building_valid(reg[8], 2));
    assert(sim::zoning_use_of_kind(0) == 0 &&
           sim::zoning_use_of_kind(8) == 2 &&
           sim::zoning_use_of_kind(9) == -1 &&
           sim::zoning_use_of_kind(99) == -1);
    auto homes = sim::select_abandonment(reg, 0, 0, 10);
    assert(homes.size() == 3);
    assert(reg[homes[0]].completed_tick == 800);
    assert(reg[homes[1]].completed_tick == 300);
    assert(reg[homes[2]].completed_tick == 100);
    auto capped = sim::select_abandonment(reg, 0, 0, 1);
    assert(capped.size() == 1 &&
           reg[capped[0]].completed_tick == 800);
    auto civic = sim::select_abandonment(reg, 0, 2, 5);
    assert(civic.size() == 1 && reg[civic[0]].kind == 3);
    assert(sim::select_abandonment(reg, 0, 0, 0).empty());
    assert(sim::select_abandonment(reg, 0, 3, 5).empty());
    assert(sim::select_abandonment(reg, -1, 0, 5).empty());
    assert(sim::select_abandonment({}, 0, 0, 5).empty());
    std::printf("placed registry ok newest-first "
                "player-immune fail-closed\n");
  }
  // ADR 0022 slice 4b-i: registry codec AVPB v1.
  // Canonical order regardless of input order, exact
  // round-trip, tamper/truncation/duplicate/wrong
  // district count all fail closed.
  {
    std::vector<sim::PlacedBuilding> reg = {
        {0, 3, 5, 5, 200, true},
        {0, 0, 1, 1, 100, true},
        {1, 1, 2, 9, 300, false},
    };
    auto bytes = sim::encode_placed_registry(reg, 2);
    assert(bytes.size() == 24 + 3 * 32);
    auto back = sim::decode_placed_registry(
        bytes.data(), bytes.size(), 2);
    assert(back && back->size() == 3);
    assert((*back)[0].cell_x == 1 && (*back)[1].kind == 3 &&
           (*back)[2].district == 1 &&
           !(*back)[2].auto_built);
    // Same set, different input order -> same bytes.
    std::vector<sim::PlacedBuilding> shuffled = {
        reg[2], reg[0], reg[1]};
    assert(sim::encode_placed_registry(shuffled, 2) ==
           bytes);
    // Empty registry round-trips (v17 migration shape).
    auto empty = sim::encode_placed_registry({}, 0);
    auto empty_back = sim::decode_placed_registry(
        empty.data(), empty.size(), 0);
    assert(empty_back && empty_back->empty());
    // Fail closed: tamper, truncate, wrong districts,
    // duplicate anchor, invalid entry.
    auto tampered = bytes;
    tampered[30] ^= 1;
    assert(!sim::decode_placed_registry(
        tampered.data(), tampered.size(), 2));
    assert(!sim::decode_placed_registry(
        bytes.data(), bytes.size() - 1, 2));
    assert(!sim::decode_placed_registry(
        bytes.data(), bytes.size(), 3));
    std::vector<sim::PlacedBuilding> dup = {reg[1], reg[1]};
    assert(sim::encode_placed_registry(dup, 2).empty());
    std::vector<sim::PlacedBuilding> bad = {
        {0, 3, 63, 0, 1, true}};  // 2x2 past edge
    assert(sim::encode_placed_registry(bad, 2).empty());
    std::printf("placed registry codec ok canonical "
                "fail-closed\n");
  }
  // ADR 0022 slice 4b-i: registry/grid cross-check.
  {
    sim::PlacementGrid g(1);
    assert(g.place(0, 1, 1));
    for (int64_t dz = 0; dz < 2; ++dz)
      for (int64_t dx = 0; dx < 2; ++dx)
        assert(g.place(0, 5 + dx, 5 + dz));
    std::vector<sim::PlacedBuilding> ok = {
        {0, 0, 1, 1, 100, true}, {0, 3, 5, 5, 200, true}};
    assert(sim::registry_consistent(ok, g));
    assert(sim::registry_consistent({}, g));
    // Entry over a free cell: inconsistent.
    std::vector<sim::PlacedBuilding> free_cell = {
        {0, 0, 9, 9, 100, true}};
    assert(!sim::registry_consistent(free_cell, g));
    // Overlapping entries (1x1 inside the 2x2): no.
    std::vector<sim::PlacedBuilding> overlap = {
        {0, 3, 5, 5, 200, true}, {0, 0, 6, 6, 300, true}};
    assert(!sim::registry_consistent(overlap, g));
    // Wrong district / invalid kind fail closed.
    std::vector<sim::PlacedBuilding> wrong = {
        {1, 0, 1, 1, 100, true}};
    assert(!sim::registry_consistent(wrong, g));
    std::printf("registry cross-check ok overlap/free "
                "fail-closed\n");
  }
  // ADR 0022 slice 4c: dezone abandonment frees newest
  // auto-built rects only; the player building and its
  // registry entry survive, capacity still shrinks.
  {
    sim::PlacementGrid grid(1);
    std::vector<sim::PlacedBuilding> reg;
    for (int64_t i = 0; i < 5; ++i) {
      assert(grid.place(0, 10 + i, 10));
      reg.push_back({0, 0, 10 + i, 10, 100 + i, true});
    }
    assert(grid.place(0, 20, 10));
    reg.push_back({0, 0, 20, 10, 999, false});  // player
    sim::DistrictTable dt;
    dt.append_row(0);
    dt.homes[0] = 100;
    sim::ZoningTable zt;
    zt.rows.push_back({0, {0, 0, 0}});  // fully dezoned
    sim::Sim dz = sim::Sim::restore(
        7, 0, sim::CohortTable{}, dt, 500000, 100, 1000,
        sim::ConstructionQueue{}, zt, grid, reg);
    assert(dz.placed_registry().size() == 6);
    for (int i = 0; i < 3600; ++i) dz.tick();  // month 1
    // Excess 100, abandon 50 permille = 5 units: all five
    // auto rects freed, player rect/entry untouched.
    assert(dz.homes() == 95);
    assert(dz.placed_registry().size() == 1 &&
           !dz.placed_registry()[0].auto_built);
    assert(dz.placement().occupied(0, 20, 10));
    assert(dz.placement().total_occupied() == 1);
    std::printf("dezone frees auto rects ok player "
                "survives\n");
  }
  // ADR 0023 slice 1: road cells pure core.
  {
    sim::PlacementGrid buildings(2);
    assert(buildings.place(0, 10, 5));       // occupied
    assert(buildings.reserve(0, 12, 5));     // reserved
    sim::RoadGrid roads(2);
    // L segment (2,5)->(6,8): 5 horizontal + 3 vertical.
    auto fresh = roads.add_segment(buildings, 0, 2, 5, 6, 8);
    assert(fresh && *fresh == 8);
    assert(roads.total_cells() == 8);
    assert(roads.road_count(0) == 8 && roads.road_count(1) == 0);
    assert(roads.is_road(0, 6, 8) && !roads.is_road(0, 7, 8));
    // Re-paving is free/idempotent; junction crossing ok.
    fresh = roads.add_segment(buildings, 0, 4, 2, 4, 8);
    assert(fresh && *fresh == 6);  // 7 cells, (4,5) already road
    assert(roads.component_count(0) == 1);
    // Blocked by occupied/reserved: atomic, no mutation.
    const uint64_t h = roads.hash();
    assert(!roads.add_segment(buildings, 0, 8, 5, 14, 5));
    assert(roads.hash() == h && !roads.is_road(0, 8, 5));
    // Hostile endpoints fail closed without hanging.
    assert(!roads.quote_segment(buildings, 0, 0, 0,
                                INT64_MAX, 0));
    assert(!roads.add_segment(buildings, 2, 0, 0, 3, 0));
    assert(!roads.add_segment(buildings, 0, -1, 0, 3, 0));
    // Frontage: 1x1 at (5,6) touches road (6,6)/(5,5);
    // far cell and hostile rect have none.
    assert(roads.has_frontage(0, 5, 6, 1, 1));
    assert(!roads.has_frontage(0, 30, 30, 2, 2));
    assert(!roads.has_frontage(0, 5, 6, 0, 1));
    assert(!roads.has_frontage(0, 5, 6, 99, 1));
    // Separate stub = second component; removal exact.
    assert(roads.add_segment(buildings, 0, 40, 40, 42, 40));
    assert(roads.component_count(0) == 2);
    assert(roads.remove_cell(0, 41, 40));
    assert(!roads.remove_cell(0, 41, 40));
    assert(roads.component_count(0) == 3);
    std::printf("roads core ok cells=%lld components=%lld\n",
                (long long)roads.total_cells(),
                (long long)roads.component_count(0));
  }
  {
    // ADR 0023 slice 2a: Sim road wiring. Pave charges
    // 2/fresh cell; re-pave free; partial prefix when
    // unaffordable; blocked mutates/charges nothing;
    // demolish exact; hostile amounts ignored.
    sim::Sim city(42);
    const int64_t t0 = city.treasury();
    city.enqueue({1, sim::CommandType::kPaveRoad,
                  sim::pack_road_segment(2, 5, 6, 8), 0});
    city.tick();
    assert(city.roads().total_cells() == 8);
    assert(city.treasury() == t0 - 16);
    assert(city.last_construction().requested == 8 &&
           city.last_construction().built == 8 &&
           city.last_construction().spent == 16);
    city.enqueue({2, sim::CommandType::kPaveRoad,
                  sim::pack_road_segment(2, 5, 6, 8), 0});
    city.tick();
    assert(city.treasury() == t0 - 16);  // re-pave free
    assert(city.last_construction().built == 0);
    sim::Sim poor = sim::Sim::restore(
        7, 0, sim::CohortTable{}, sim::DistrictTable{},
        /*treasury=*/5, 100, 1000);
    poor.enqueue({1, sim::CommandType::kPaveRoad,
                  sim::pack_road_segment(2, 5, 6, 8), 0});
    poor.tick();
    assert(poor.roads().total_cells() == 2);  // prefix
    assert(poor.roads().is_road(0, 3, 5) &&
           !poor.roads().is_road(0, 4, 5));
    assert(poor.treasury() == 1);
    assert(poor.last_construction().requested == 8 &&
           poor.last_construction().built == 2 &&
           poor.last_construction().spent == 4);
    sim::PlacementGrid grid(1);
    assert(grid.place(0, 10, 5));
    sim::Sim blocked = sim::Sim::restore(
        7, 0, sim::CohortTable{}, sim::DistrictTable{},
        /*treasury=*/1000, 100, 1000,
        sim::ConstructionQueue{}, sim::ZoningTable{}, grid);
    blocked.enqueue({1, sim::CommandType::kPaveRoad,
                     sim::pack_road_segment(8, 5, 14, 5), 0});
    blocked.tick();
    assert(blocked.roads().total_cells() == 0);
    assert(blocked.treasury() == 1000);
    assert(blocked.last_construction().requested == -1);
    city.enqueue({3, sim::CommandType::kDemolishRoad,
                  6 + 64 * 8, 0});
    city.tick();
    assert(city.roads().total_cells() == 7);
    assert(city.last_construction().built == -1);
    city.enqueue({4, sim::CommandType::kPaveRoad, -5, 0});
    city.enqueue({5, sim::CommandType::kPaveRoad,
                  int64_t{1} << 40, 0});
    city.tick();
    city.tick();
    assert(city.roads().total_cells() == 7);
    // Restore: overlapping roads fail closed to empty;
    // clean roads restore exact.
    sim::RoadGrid bad(1), good(1);
    sim::PlacementGrid empty(1);
    assert(bad.add_segment(empty, 0, 10, 5, 12, 5));
    assert(good.add_segment(empty, 0, 20, 5, 22, 5));
    sim::Sim r1 = sim::Sim::restore(
        7, 0, sim::CohortTable{}, sim::DistrictTable{},
        0, 100, 1000, sim::ConstructionQueue{},
        sim::ZoningTable{}, grid, {}, bad);
    assert(r1.roads().total_cells() == 0);
    sim::Sim r2 = sim::Sim::restore(
        7, 0, sim::CohortTable{}, sim::DistrictTable{},
        0, 100, 1000, sim::ConstructionQueue{},
        sim::ZoningTable{}, grid, {}, good);
    assert(r2.roads().total_cells() == 3);
    std::printf("roads sim wiring ok\n");
  }
  {
    // Slices 8m-8o HUD density: exact under 10000,
    // k/M/B above, half-up, promotion, negatives.
    using sim::format_compact;
    assert(format_compact(0) == "0");
    assert(format_compact(618) == "618");
    assert(format_compact(9999) == "9999");
    assert(format_compact(10000) == "10k");
    assert(format_compact(12345) == "12.35k");
    assert(format_compact(12344) == "12.34k");
    assert(format_compact(100000) == "100k");
    assert(format_compact(1081053) == "1.08M");
    assert(format_compact(999999) == "1M");
    assert(format_compact(190300000) == "190.3M");
    assert(format_compact(-2500000) == "-2.5M");
    assert(format_compact(-618) == "-618");
    assert(format_compact(12345678901LL) == "12.35B");
    // Founding district line unchanged in fields/order;
    // megacity line stays phone-width.
    const std::string founding = sim::district_hud_line(
        0, 618, 1000, 300, 300, 42, 944, 2, 94, 10, 12,
        30, 1, 900, 50);
    assert(founding ==
           "D0 pop=618 homes=1000 jobs=300 emp=300 "
           "unemp=42 util=944 tier=2 queued=94 "
           "cells=10/12 roads=30 access=900 edge=50");
    const std::string mega = sim::district_hud_line(
        3, 1081053, 1400000, 900000, 700000, 12345, 914,
        3, 54321, 4096, 4096, 20000, 1, 1000, 100);
    assert(mega.find("pop=1.08M") != std::string::npos);
    assert(mega.size() < 130);
    assert(sim::objective_hud_line(0, 7, 100, 0, 0, 0) ==
           "objective: all 7 complete");
    assert(sim::objective_hud_line(7, 6, 58, 419000,
                                   0, 56) ==
           "objective 7 (58%): +419k pop +0 treasury "
           "+56 utility");
    // Slice 8ah: VI labels, EN default byte-equal above;
    // hostile lang codes fall back to English.
    const std::string founding_vi = sim::district_hud_line(
        0, 618, 1000, 300, 300, 42, 944, 2, 94, 10, 12,
        30, 1, 900, 50, sim::HudLang::kVi);
    assert(founding_vi ==
           "D0 dân=618 nhà=1000 việc=300 có-việc=300 "
           "thất-nghiệp=42 hài-lòng=944 mức=2 đang-xây=94 "
           "ô=10/12 đường=30 tiếp-cận=900 ven=50");
    assert(sim::objective_hud_line(0, 7, 100, 0, 0, 0,
                                   sim::HudLang::kVi) ==
           "mục tiêu: xong cả 7");
    assert(sim::objective_hud_line(7, 6, 58, 419000, 0, 56,
                                   sim::HudLang::kVi) ==
           "mục tiêu 7 (58%): +419k dân +0 ngân sách "
           "+56 hài lòng");
    assert(sim::hud_lang_from_code(1) == sim::HudLang::kVi);
    assert(sim::hud_lang_from_code(99) == sim::HudLang::kEn);
    assert(sim::hud_lang_from_code(-1) == sim::HudLang::kEn);
    // Slice 8bb in-game date: 3600 ticks/month, 1-based.
    assert(sim::city_date_line(0) == "Year 1 Month 1");
    assert(sim::city_date_line(3599) == "Year 1 Month 1");
    assert(sim::city_date_line(3600) == "Year 1 Month 2");
    assert(sim::city_date_line(3600 * 12) == "Year 2 Month 1");
    assert(sim::city_date_line(-5) == "Year 1 Month 1");
    // Slice 8bk budget trend line.
    assert(sim::budget_trend_line(33700) == "+33.7k/mo");
    assert(sim::budget_trend_line(-2500) == "-2500/mo");
    assert(sim::budget_trend_line(0) == "0/mo");
    assert(sim::budget_trend_line(33700, sim::HudLang::kVi) ==
           "+33.7k/tháng");
    // Slice 8bo treasury runway.
    assert(sim::budget_runway_line(100000, -2500) ==
           " runway=~40mo");
    assert(sim::budget_runway_line(100000, 2500).empty());
    assert(sim::budget_runway_line(0, -2500).empty());
    assert(sim::budget_runway_line(-5000, -2500).empty());
    assert(sim::budget_runway_line(999999999, -1) ==
           " runway=~999mo");
    assert(sim::budget_runway_line(7500, -2500,
                                   sim::HudLang::kVi) ==
           " dự trữ ~3 tháng");
    // Slices 8bq/8br capacity fill.
    assert(sim::housing_fill_line(618, 1000) == " occ=61%");
    assert(sim::housing_fill_line(1500, 1000) == " occ=150%");
    assert(sim::housing_fill_line(10, 0).empty());
    assert(sim::housing_fill_line(0, 1000) == " occ=0%");
    assert(sim::jobs_fill_line(300, 300) == " jobs=100%");
    assert(sim::jobs_fill_line(1, 3) == " jobs=33%");
    assert(sim::jobs_fill_line(5, 0).empty());
    assert(sim::housing_fill_line(618, 1000,
                                  sim::HudLang::kVi) ==
           " nhà-ở=61%");
    assert(sim::city_date_line(3600 * 25, sim::HudLang::kVi) ==
           "Năm 3 Tháng 2");
    assert(sim::expansion_line(2, 999, 500000,
                               sim::HudLang::kVi)
               .find("mở rộng: quận D2 cần 1000 dân") ==
           0);
    std::printf("hud density ok mega_len=%zu\n",
                mega.size());
  }
  std::printf("ALL TESTS PASSED\n");
  return 0;
}
