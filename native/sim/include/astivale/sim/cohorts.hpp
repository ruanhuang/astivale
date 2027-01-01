#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "astivale/core/apportion.hpp"
#include "astivale/core/fixed.hpp"

namespace astivale::sim {

// Authoritative population state as aggregate cohort tables (SoA),
// never per-resident objects. A cohort is one (district, age band,
// income band) cell. Integer counts only; updates iterate in fixed
// index order so results are thread-count and device independent
// when combined with core::parallel_for disjoint slices.
struct CohortTable {
  std::vector<int32_t> district;   // district id per cohort
  std::vector<int64_t> residents;  // authoritative count
  std::vector<int64_t> employed;
  std::vector<int64_t> income;     // fixed-point raw (Q32.32) per month

  size_t size() const { return residents.size(); }
  void resize(size_t n) {
    district.assign(n, 0);
    residents.assign(n, 0);
    employed.assign(n, 0);
    income.assign(n, 0);
  }
  // Invariants (master plan 11.5, I1-I3 subset for this table):
  // consistent column lengths, non-negative counts, employed is a
  // subset of residents. Checked in debug/property tests; a false
  // result means a transfer bug, never a state to save or render.
  bool invariants_hold() const {
    if (district.size() != residents.size() ||
        employed.size() != residents.size() ||
        income.size() != residents.size())
      return false;
    for (size_t i = 0; i < size(); ++i) {
      if (district[i] < 0 || residents[i] < 0 || employed[i] < 0 ||
          income[i] < 0)
        return false;
      if (employed[i] > residents[i]) return false;
    }
    return true;
  }
  int64_t total_residents() const {
    int64_t t = 0;
    for (int64_t v : residents) t += v;
    return t;
  }
  uint64_t state_hash() const {
    uint64_t h = core::kHashSeed;
    for (size_t i = 0; i < size(); ++i) {
      h = core::hash_mix(h, static_cast<uint64_t>(district[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(residents[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(employed[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(income[i]));
    }
    return h;
  }
};

// Monthly demographic step (Phase 1): births and deaths per cohort
// from per-mille rates via stochastic rounding keyed by
// (seed, tick, cohort, process), so the result is identical on
// every device/thread count and replayable from the command log.
// Accounting is exact: total_after == total_before + births -
// deaths. Employed scales down proportionally when a cohort
// shrinks (never above residents, invariant I3); newborns are not
// employed. Rates clamp to [0, 1000] per mille; counts clamp to
// [0, kMaxCohortResidents]. A table failing invariants is left
// untouched and reports zero (fail closed, never "repair" silently).
struct CohortStepResult {
  int64_t births = 0;
  int64_t deaths = 0;
  bool applied = false;
};
inline constexpr int64_t kMaxCohortResidents = int64_t{4'000'000'000'000LL};

// capacity >= 0 caps total residents after the step: births that
// would exceed it are not counted (exact accounting preserved).
// -1 (default) means uncapped.
inline CohortStepResult cohort_monthly_step(CohortTable* table,
                                            uint64_t seed, uint64_t tick,
                                            int64_t birth_per_mille,
                                            int64_t death_per_mille,
                                            int64_t capacity = -1) {
  CohortStepResult out;
  if (!table || !table->invariants_hold()) return out;
  auto clamp_rate = [](int64_t r) {
    return r < 0 ? int64_t{0} : (r > 1000 ? int64_t{1000} : r);
  };
  const int64_t birth_rate = clamp_rate(birth_per_mille);
  const int64_t death_rate = clamp_rate(death_per_mille);
  __int128 running_total = table->total_residents();
  for (size_t i = 0; i < table->size(); ++i) {
    const int64_t before = table->residents[i];
    if (before == 0) continue;
    auto expected = [&](int64_t rate) {
      __int128 raw = static_cast<__int128>(before) * rate;
      raw = (raw << core::Fixed::kFracBits) / 1000;
      if (raw > INT64_MAX) raw = INT64_MAX;
      return core::Fixed::from_raw(static_cast<int64_t>(raw));
    };
    const uint64_t key_base = tick * 0x100000001B3ull +
                              static_cast<uint64_t>(i) * 2;
    int64_t births = core::stochastic_round(
        expected(birth_rate), core::rng_next(seed, key_base));
    int64_t deaths = core::stochastic_round(
        expected(death_rate), core::rng_next(seed, key_base + 1));
    if (deaths > before + births) deaths = before + births;
    if (capacity >= 0) {
      // running_total includes not-yet-stepped cohorts at their
      // before counts, so capping against it never overshoots.
      __int128 headroom = static_cast<__int128>(capacity) -
                          (running_total - deaths);
      if (headroom < births) births = headroom > 0 ? static_cast<int64_t>(headroom) : 0;
      if (deaths > before + births) deaths = before + births;
    }
    __int128 after128 = static_cast<__int128>(before) + births - deaths;
    int64_t after = after128 > kMaxCohortResidents
                        ? kMaxCohortResidents
                        : static_cast<int64_t>(after128);
    // Keep exact accounting even when the cap bites: excess births
    // are not counted as born.
    births = after - before + deaths;
    if (after < before && before > 0) {
      __int128 emp = static_cast<__int128>(table->employed[i]) * after;
      table->employed[i] = static_cast<int64_t>(emp / before);
    }
    if (table->employed[i] > after) table->employed[i] = after;
    table->residents[i] = after;
    running_total += after - before;
    out.births += births;
    out.deaths += deaths;
  }
  out.applied = table->invariants_hold();
  return out;
}

// Employment assignment (Phase 1): distribute available jobs over
// cohorts proportional to residents (largest-remainder, exact
// conservation), capped by labour participation. assigned ==
// min(jobs, floor(total_residents * participation_per_mille/1000))
// exactly; per-cohort employed never exceeds residents (I3).
// Deterministic, index-ordered; hostile inputs clamp; a broken
// table is left untouched (fail closed).
struct EmploymentResult {
  int64_t assigned = 0;
  bool applied = false;
};
inline EmploymentResult assign_employment(CohortTable* table,
                                          int64_t jobs_available,
                                          int64_t participation_per_mille) {
  EmploymentResult out;
  if (!table || !table->invariants_hold()) return out;
  const int64_t part = participation_per_mille < 0 ? 0
      : (participation_per_mille > 1000 ? 1000 : participation_per_mille);
  const int64_t total = table->total_residents();
  __int128 eligible = static_cast<__int128>(total) * part / 1000;
  int64_t target = jobs_available < 0 ? 0 : jobs_available;
  if (static_cast<__int128>(target) > eligible)
    target = static_cast<int64_t>(eligible);
  std::vector<int64_t> shares;
  if (!core::largest_remainder(target, table->residents, &shares))
    return out;  // only when total==0 and target>0 (impossible: capped)
  for (size_t i = 0; i < table->size(); ++i) {
    if (shares[i] > table->residents[i]) shares[i] = table->residents[i];
    table->employed[i] = shares[i];
    out.assigned += shares[i];
  }
  out.applied = table->invariants_hold() && out.assigned == target;
  return out;
}

}  // namespace astivale::sim
