#pragma once
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <array>
#include <vector>
#include "astivale/core/apportion.hpp"
#include "astivale/core/fixed.hpp"
#include "astivale/sim/condition.hpp"
#include "astivale/sim/geography.hpp"
#include "astivale/sim/congestion.hpp"
#include "astivale/sim/transit.hpp"
#include "astivale/sim/goods.hpp"
#include "astivale/sim/construction.hpp"
#include "astivale/sim/land_value.hpp"
#include "astivale/sim/pollution.hpp"
#include "astivale/sim/utilities.hpp"

namespace astivale::sim {

// Authoritative population state as aggregate cohort tables (SoA),
// never per-resident objects. A cohort is one (district, age band,
// income band) cell. Integer counts only; updates iterate in fixed
// index order so results are thread-count and device independent
// when combined with core::parallel_for disjoint slices.
struct CohortTable {
  std::vector<int32_t> district;   // district id per cohort
  std::vector<int32_t> age_band;   // 0..5 (ADR 0005 slice 1)
  std::vector<int32_t> income_band;  // 0..4 (ADR 0005 slice 1)
  std::vector<int64_t> residents;  // authoritative count
  std::vector<int64_t> employed;
  std::vector<int64_t> income;     // fixed-point raw (Q32.32) per month

  size_t size() const { return residents.size(); }
  void resize(size_t n) {
    district.assign(n, 0);
    // Founding/migrated cohorts: working-age, middle income.
    age_band.assign(n, 2);
    income_band.assign(n, 2);
    residents.assign(n, 0);
    employed.assign(n, 0);
    income.assign(n, 0);
  }
  void append_row(int32_t district_id, int32_t age = 2,
                  int32_t income_b = 2) {
    district.push_back(district_id);
    age_band.push_back(age);
    income_band.push_back(income_b);
    residents.push_back(0);
    employed.push_back(0);
    income.push_back(0);
  }
  // Invariants (master plan 11.5, I1-I3 subset for this table):
  // consistent column lengths, non-negative counts, employed is a
  // subset of residents. Checked in debug/property tests; a false
  // result means a transfer bug, never a state to save or render.
  bool invariants_hold() const {
    if (district.size() != residents.size() ||
        age_band.size() != residents.size() ||
        income_band.size() != residents.size() ||
        employed.size() != residents.size() ||
        income.size() != residents.size())
      return false;
    for (size_t i = 0; i < size(); ++i) {
      if (district[i] < 0 || age_band[i] < 0 || age_band[i] > 5 ||
          income_band[i] < 0 || income_band[i] > 4 ||
          residents[i] < 0 || employed[i] < 0 || income[i] < 0)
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
      h = core::hash_mix(h, static_cast<uint64_t>(age_band[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(income_band[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(residents[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(employed[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(income[i]));
    }
    return h;
  }
  // Pre-band hash (AVCS v1 / snapshot <= v6): verifies old saves
  // before they migrate to default bands and re-hash.
  uint64_t state_hash_pre_bands() const {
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

// Labour participation per age band (ADR 0005 slice 2,
// placeholder [GT]): children 0, prime age 850, older workers
// 500, retired 50 per mille. Out-of-range band -> 0 (fail
// closed). Wired into commuting employment + DistrictSummary
// (ADR 0005 slice 2), replacing the flat 600 placeholder.
inline int64_t participation_per_mille_for_age_band(int32_t band) {
  switch (band) {
    case 2: case 3: return 850;
    case 4: return 500;
    case 5: return 50;
    default: return 0;  // bands 0-1 children, invalid bands
  }
}
// Eligible workers in one district (district < 0 = whole
// table): sum over cohorts of floor(residents * participation
// / 1000), exact integer arithmetic, saturating. Broken table
// -> -1 (fail closed, distinct from a real zero).
inline int64_t cohort_eligible_workers(const CohortTable& table,
                                       int32_t district = -1) {
  if (!table.invariants_hold()) return -1;
  __int128 total = 0;
  for (size_t i = 0; i < table.size(); ++i) {
    if (district >= 0 && table.district[i] != district) continue;
    total += static_cast<__int128>(table.residents[i]) *
             participation_per_mille_for_age_band(table.age_band[i]) /
             1000;
  }
  return total > INT64_MAX ? INT64_MAX
                           : static_cast<int64_t>(total);
}

// Age-band demographic weights (ADR 0005 follow-up, placeholder
// [GT]), per mille relative to the base rates passed to
// cohort_monthly_step. Births come only from fertile bands
// (2 prime, 3 lower, 4 residual); children and retired cohorts
// produce none. Mortality concentrates in band 5 (70+): 13x the
// prime-age weight, while school-age band 1 is the safest.
// Out-of-range band -> 0 (fail closed; invariants already
// reject such rows before the step runs).
inline int64_t birth_weight_per_mille_for_age_band(int32_t band) {
  switch (band) {
    case 2: return 1000;
    case 3: return 600;
    case 4: return 50;
    default: return 0;
  }
}
inline int64_t death_weight_per_mille_for_age_band(int32_t band) {
  switch (band) {
    case 0: return 200;
    case 1: return 100;
    case 2: return 300;
    case 3: return 600;
    case 4: return 1500;
    case 5: return 4000;
    default: return 0;
  }
}

// Needs-driven demography (placeholder [GT], readable causality):
// effective health coverage lowers mortality (multiplier 1300 at
// no coverage, 1000 at neutral 500, 700 at full); education
// lowers fertility (demographic transition: 1150 / 1000 / 850)
// while health nudges births up slightly (+/-50). Inputs are
// effective coverage milliunits, clamped to [0, 1000]; outputs
// are per-mille multipliers on the base rates, clamped to
// [500, 1600] so services modulate, never switch off, demography.
struct DemographicMultipliers {
  int64_t birth_milli = 1000;
  int64_t death_milli = 1000;
};
inline DemographicMultipliers demographic_multipliers_for(
    int64_t health_milli, int64_t education_milli,
    int64_t pollution_milli = 0) {
  auto clamp_milli = [](int64_t v) {
    return v < 0 ? int64_t{0} : (v > 1000 ? int64_t{1000} : v);
  };
  const int64_t health = clamp_milli(health_milli);
  const int64_t education = clamp_milli(education_milli);
  DemographicMultipliers out;
  // ADR 0011 slice 3: pollution raises mortality by
  // pollution/5 milliunits [GT] (750 -> +150), same clamp
  // band, so health coverage can offset but never erase it
  // at equal coverage. Hostile pollution clamps to [0,1000].
  out.death_milli =
      1300 - 3 * health / 5 + clamp_milli(pollution_milli) / 5;
  out.birth_milli = 1150 - 3 * education / 10 + (health - 500) / 10;
  auto clamp_mult = [](int64_t v) {
    return v < 500 ? int64_t{500} : (v > 1600 ? int64_t{1600} : v);
  };
  out.birth_milli = clamp_mult(out.birth_milli);
  out.death_milli = clamp_mult(out.death_milli);
  return out;
}
struct DistrictDemography {
  int32_t district = 0;
  DemographicMultipliers multipliers;
};

// Monthly demographic step (Phase 1): births and deaths per cohort
// from per-mille base rates scaled by the age-band weights above,
// via stochastic rounding keyed by (seed, tick, cohort, process),
// so the result is identical on every device/thread count and
// replayable from the command log. Newborns land in the
// (district, age band 0, parent income band) cell, found or
// appended in parent-row order, never duplicated; they are not
// employed and cannot die in their birth month (all rates read
// the table as it stood at entry). Accounting is exact:
// total_after == total_before + births - deaths, including when
// the housing capacity or the per-cohort cap refuses births
// (refused births are not counted). Employed scales down
// proportionally when a cohort shrinks (never above residents,
// invariant I3). Rates clamp to [0, 1000] per mille; counts clamp
// to [0, kMaxCohortResidents]. A table failing invariants is left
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
// district_rates (optional): per-district multipliers from
// demographic_multipliers_for; a district absent from the list
// (or a hostile multiplier) reads neutral/clamped, never zero.
inline CohortStepResult cohort_monthly_step(
    CohortTable* table, uint64_t seed, uint64_t tick,
    int64_t birth_per_mille, int64_t death_per_mille,
    int64_t capacity = -1,
    const std::vector<DistrictDemography>* district_rates =
        nullptr) {
  CohortStepResult out;
  if (!table || !table->invariants_hold()) return out;
  auto clamp_rate = [](int64_t r) {
    return r < 0 ? int64_t{0} : (r > 1000 ? int64_t{1000} : r);
  };
  const int64_t birth_rate = clamp_rate(birth_per_mille);
  const int64_t death_rate = clamp_rate(death_per_mille);
  const size_t initial_rows = table->size();
  const std::vector<int64_t> entry_residents = table->residents;
  struct Birth { int32_t district; int32_t income; int64_t count; };
  std::vector<Birth> births_pending;
  __int128 running_total = table->total_residents();
  for (size_t i = 0; i < initial_rows; ++i) {
    const int64_t before = entry_residents[i];
    if (before == 0) continue;
    DemographicMultipliers mult;
    if (district_rates) {
      for (const DistrictDemography& d : *district_rates)
        if (d.district == table->district[i]) {
          mult = d.multipliers;
          break;
        }
    }
    auto clamp_mult = [](int64_t v) {
      return v < 500 ? int64_t{500}
                     : (v > 1600 ? int64_t{1600} : v);
    };
    const int64_t birth_mult = clamp_mult(mult.birth_milli);
    const int64_t death_mult = clamp_mult(mult.death_milli);
    auto expected = [&](int64_t rate, int64_t weight,
                        int64_t multiplier) {
      __int128 raw = static_cast<__int128>(before) * rate * weight *
                     multiplier;
      raw = (raw << core::Fixed::kFracBits) / 1000000000;
      if (raw > INT64_MAX) raw = INT64_MAX;
      return core::Fixed::from_raw(static_cast<int64_t>(raw));
    };
    const uint64_t key_base = tick * 0x100000001B3ull +
                              static_cast<uint64_t>(i) * 2;
    int64_t births = core::stochastic_round(
        expected(birth_rate,
                 birth_weight_per_mille_for_age_band(
                     table->age_band[i]),
                 birth_mult),
        core::rng_next(seed, key_base));
    int64_t deaths = core::stochastic_round(
        expected(death_rate,
                 death_weight_per_mille_for_age_band(
                     table->age_band[i]),
                 death_mult),
        core::rng_next(seed, key_base + 1));
    if (deaths > before) deaths = before;
    if (capacity >= 0) {
      // running_total includes not-yet-stepped cohorts at their
      // entry counts, so capping against it never overshoots.
      __int128 headroom = static_cast<__int128>(capacity) -
                          (running_total - deaths);
      if (headroom < births)
        births = headroom > 0 ? static_cast<int64_t>(headroom) : 0;
    }
    const int64_t after = before - deaths;
    if (after < before && before > 0) {
      __int128 emp = static_cast<__int128>(table->employed[i]) * after;
      table->employed[i] = static_cast<int64_t>(emp / before);
    }
    if (table->employed[i] > after) table->employed[i] = after;
    table->residents[i] = after;
    running_total += births - deaths;
    if (births > 0)
      births_pending.push_back(
          {table->district[i], table->income_band[i], births});
    out.births += births;
    out.deaths += deaths;
  }
  // Place newborns after every death is applied, so a band-0
  // destination row that already existed is not re-stepped and
  // appended rows are never iterated this month.
  for (const Birth& b : births_pending) {
    size_t idx = table->size();
    for (size_t i = 0; i < table->size(); ++i)
      if (table->district[i] == b.district &&
          table->age_band[i] == 0 &&
          table->income_band[i] == b.income) {
        idx = i;
        break;
      }
    if (idx == table->size()) {
      table->append_row(b.district, 0, b.income);
      idx = table->size() - 1;
    }
    __int128 after =
        static_cast<__int128>(table->residents[idx]) + b.count;
    int64_t placed = b.count;
    if (after > kMaxCohortResidents)
      placed = static_cast<int64_t>(kMaxCohortResidents -
                                    table->residents[idx]);
    if (placed < 0) placed = 0;
    table->residents[idx] += placed;
    out.births -= b.count - placed;  // refused: not counted born
  }
  out.applied = table->invariants_hold();
  return out;
}

// Monthly aging transition (ADR 0005 slice 4): each cohort
// moves stochastic-round(residents / band_width_months) to
// the next age band in the same (district, income) cell;
// band 5 is absorbing. Widths: 60/156/204/240/180 months for
// bands 0-4 (ages 0-4/5-17/18-34/35-54/55-69, band 5 = 70+).
// Moves are computed from the table as it stood at entry, so
// nobody ages twice in one month; destination rows are
// found or appended in source-row order, never duplicated.
// Residents and employed are conserved exactly (employed
// moves proportionally, floor, all when a cohort empties).
// Stochastic rounding keyed (seed, tick, cohort, process 9):
// deterministic and replayable. Broken table: untouched,
// applied=false (fail closed). Returns total moved.
struct AgingResult {
  int64_t moved = 0;
  bool applied = false;
};
inline AgingResult cohort_age_transition(CohortTable* table,
                                         uint64_t seed,
                                         uint64_t tick) {
  AgingResult out;
  if (!table || !table->invariants_hold()) return out;
  const int64_t width[5] = {60, 156, 204, 240, 180};
  const size_t initial_rows = table->size();
  struct Move { size_t from; int64_t residents; int64_t employed; };
  std::vector<Move> moves;
  for (size_t i = 0; i < initial_rows; ++i) {
    const int32_t band = table->age_band[i];
    if (band >= 5 || table->residents[i] == 0) continue;
    __int128 raw = static_cast<__int128>(table->residents[i]);
    raw = (raw << core::Fixed::kFracBits) / width[band];
    if (raw > INT64_MAX) raw = INT64_MAX;
    int64_t move = core::stochastic_round(
        core::Fixed::from_raw(static_cast<int64_t>(raw)),
        core::rng_next(seed, tick * 0x100000001B3ull +
                                 static_cast<uint64_t>(i) * 4 + 9));
    if (move > table->residents[i]) move = table->residents[i];
    if (move <= 0) continue;
    const int64_t emp =
        move == table->residents[i]
            ? table->employed[i]
            : static_cast<int64_t>(
                  static_cast<__int128>(table->employed[i]) * move /
                  table->residents[i]);
    moves.push_back({i, move, emp});
  }
  for (const Move& m : moves) {
    const int32_t district = table->district[m.from];
    const int32_t next_band = table->age_band[m.from] + 1;
    const int32_t income = table->income_band[m.from];
    size_t idx = table->size();
    for (size_t i = 0; i < table->size(); ++i)
      if (table->district[i] == district &&
          table->age_band[i] == next_band &&
          table->income_band[i] == income) {
        idx = i;
        break;
      }
    if (idx == table->size()) {
      table->append_row(district, next_band, income);
      idx = table->size() - 1;
    }
    table->residents[m.from] -= m.residents;
    table->employed[m.from] -= m.employed;
    table->residents[idx] += m.residents;
    table->employed[idx] += m.employed;
    out.moved += m.residents;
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

// Inter-district migration transfer (plan 11.4): move up to
// `amount` residents from district `from` to district `to`,
// taking from source cohorts in index order into the first
// destination cohort (appended if the district is new and anyone
// actually moves). Residents are conserved exactly; employed
// moves proportionally per source cohort (floor, all of it when
// the cohort empties), so employed is conserved too and I3 holds.
// Same-district, non-positive amount, negative district or a
// broken table move nobody (fail closed, table untouched).
struct TransferResult {
  int64_t moved = 0;
  int64_t employed_moved = 0;
  bool applied = false;
};
inline TransferResult cohort_transfer(CohortTable* table,
                                      int32_t from, int32_t to,
                                      int64_t amount) {
  TransferResult out;
  if (!table || from < 0 || to < 0 || from == to || amount <= 0)
    return out;
  if (!table->invariants_hold()) return out;
  int64_t available = 0;
  for (size_t i = 0; i < table->size(); ++i)
    if (table->district[i] == from) available += table->residents[i];
  const int64_t moved = amount < available ? amount : available;
  if (moved == 0) { out.applied = true; return out; }
  size_t dest = table->size();
  for (size_t i = 0; i < table->size(); ++i)
    if (table->district[i] == to) { dest = i; break; }
  if (dest == table->size()) {
    table->append_row(to);
  }
  int64_t remaining = moved;
  for (size_t i = 0; i < table->size() && remaining > 0; ++i) {
    if (i == dest || table->district[i] != from) continue;
    const int64_t before = table->residents[i];
    if (before == 0) continue;
    const int64_t take = remaining < before ? remaining : before;
    const int64_t emp = take == before
        ? table->employed[i]
        : static_cast<int64_t>(static_cast<__int128>(table->employed[i]) *
                               take / before);
    table->residents[i] -= take;
    table->employed[i] -= emp;
    table->residents[dest] += take;
    table->employed[dest] += emp;
    out.employed_moved += emp;
    remaining -= take;
  }
  out.moved = moved - remaining;
  out.applied = remaining == 0 && table->invariants_hold();
  return out;
}

// Per-district totals for HUD/presentation and utility checks:
// derived from the cohort table, sorted by district id so the
// result never depends on cohort append order. Broken table
// yields an empty result (fail closed).
struct DistrictTotals {
  int32_t district = 0;
  int64_t residents = 0;
  int64_t employed = 0;
};
inline std::vector<DistrictTotals> district_totals(
    const CohortTable& table) {
  std::vector<DistrictTotals> out;
  if (!table.invariants_hold()) return out;
  for (size_t i = 0; i < table.size(); ++i) {
    auto it = std::find_if(out.begin(), out.end(), [&](const auto& d) {
      return d.district == table.district[i];
    });
    if (it == out.end()) {
      out.push_back({table.district[i], 0, 0});
      it = out.end() - 1;
    }
    it->residents += table.residents[i];
    it->employed += table.employed[i];
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.district < b.district;
  });
  return out;
}

// District needs satisfaction s_k (plan 11.3): eight needs in
// milliunits [0, 1000] (fixed-point, never float). Utility
// U_d = sum_k w_k * s_k (plan 11.4) with placeholder weights
// [GT] summing to 1000, so U_d stays in [0, 1000] milliunits
// and 500 is the neutral/outside reference. Inputs clamp, so a
// hostile or corrupt coverage value can never push utility out
// of range; the function is pure integer arithmetic, identical
// on every device. Per-income-band weights w_k(income_band)
// are below (ADR 0005 slice 2b); district utility is the
// resident-weighted average over bands present.
// Occupancy-based housing satisfaction (ADR 0026 slice 6z,
// replaces vacant-share): residents who are housed are
// satisfied even when the district is full -- vacant share
// read a full, well-served district at ~0-285 and made
// objective 3 (10000 pop at utility >= 600) structurally
// unreachable (slice 6y). Spacious (occupancy <= 50%) reads
// 1000, full (100%) reads 700 [GT], overcrowding decays as
// 700 * capacity / residents (2x over = 350). No homes reads
// 0; an empty district with homes reads 1000 (settlers are
// not repelled). Pure integer arithmetic, hostile inputs
// clamp. Immigration volume is still capped separately by
// vacant capacity in external_migration, so a full district
// stays attractive to its residents without admitting more.
inline int64_t housing_need_milli(int64_t residents,
                                  int64_t capacity) {
  if (capacity <= 0) return 0;
  if (residents <= 0) return 1000;
  if (static_cast<__int128>(residents) * 2 <= capacity)
    return 1000;
  if (residents <= capacity) {
    // Linear 1000 at 50% occupancy to 700 at 100%:
    // 1000 - 600 * (residents - capacity/2) / capacity.
    const __int128 drop = static_cast<__int128>(600) *
                          (2 * static_cast<__int128>(residents) -
                           capacity) /
                          (2 * static_cast<__int128>(capacity));
    return 1000 - static_cast<int64_t>(drop);
  }
  return static_cast<int64_t>(static_cast<__int128>(700) *
                              capacity / residents);
}
struct DistrictNeeds {
  int64_t housing = 500;
  int64_t food = 500;
  int64_t health = 500;
  int64_t education = 500;
  int64_t leisure = 500;
  int64_t safety = 500;
  int64_t transport = 500;
  int64_t environment = 500;
};
// Per-income-band utility weights w_k(income_band) (ADR 0005
// slice 2b, placeholder [GT]): order is housing, food, health,
// education, leisure, safety, transport, environment. Low bands
// weight housing/food/safety higher, high bands weight
// education/leisure/environment higher. Every set sums to
// exactly 1000 per mille, so U stays in [0, 1000]. Band 2
// (middle, the founding/migrated default) is the original
// single weight set, so default-band cities are unchanged.
// Out-of-range band returns all zeros (fail closed; callers
// treat its utility as neutral, never as a real preference).
inline std::array<int64_t, 8> utility_weights_for_income_band(
    int32_t band) {
  switch (band) {
    case 0: return {300, 200, 125, 75, 25, 125, 100, 50};
    case 1: return {275, 175, 125, 100, 50, 100, 100, 75};
    case 2: return {250, 150, 125, 125, 75, 100, 100, 75};
    case 3: return {225, 125, 125, 150, 100, 100, 100, 75};
    case 4: return {200, 100, 100, 175, 150, 100, 75, 100};
    default: return {0, 0, 0, 0, 0, 0, 0, 0};
  }
}
inline int64_t district_utility_milli_for_income_band(
    const DistrictNeeds& n, int32_t band) {
  if (band < 0 || band > 4) return 500;  // neutral, fail closed
  auto clamp = [](int64_t v) {
    return v < 0 ? int64_t{0} : (v > 1000 ? int64_t{1000} : v);
  };
  const std::array<int64_t, 8> s = {
      clamp(n.housing), clamp(n.food), clamp(n.health),
      clamp(n.education), clamp(n.leisure), clamp(n.safety),
      clamp(n.transport), clamp(n.environment)};
  const std::array<int64_t, 8> w =
      utility_weights_for_income_band(band);
  __int128 acc = 0;
  for (size_t k = 0; k < 8; ++k)
    acc += static_cast<__int128>(s[k]) * w[k];
  return static_cast<int64_t>(acc / 1000);
}
inline int64_t district_utility_milli(const DistrictNeeds& n) {
  // Middle-band (default) utility; kept for empty districts
  // and callers without a cohort mix.
  return district_utility_milli_for_income_band(n, 2);
}
// Resident-weighted district utility: U_d averaged over the
// income bands actually living in the district, weighted by
// residents per band (exact integer arithmetic, floor). A
// single-band district returns that band's utility exactly; an
// empty district returns the middle-band utility (settlers
// have no mix yet). Broken table or negative district -> -1
// (fail closed, distinct from a real utility in [0, 1000]).
inline int64_t district_utility_milli_resident_weighted(
    const DistrictNeeds& n, const CohortTable& cohorts,
    int32_t district) {
  if (district < 0 || !cohorts.invariants_hold()) return -1;
  __int128 weighted = 0;
  __int128 total = 0;
  for (size_t i = 0; i < cohorts.size(); ++i) {
    if (cohorts.district[i] != district ||
        cohorts.residents[i] == 0)
      continue;
    weighted += static_cast<__int128>(cohorts.residents[i]) *
                district_utility_milli_for_income_band(
                    n, cohorts.income_band[i]);
    total += cohorts.residents[i];
  }
  if (total == 0) return district_utility_milli(n);
  return static_cast<int64_t>(weighted / total);
}

// Service coverage feeding needs s_k (plan 11.3): a district's
// food/health/education satisfaction is the share of residents
// its service capacity can serve, in milliunits [0, 1000].
// Capacity counts residents served at full coverage (a clinic
// for 2,000 in a district of 4,000 gives health = 500). Pure
// integer arithmetic; hostile inputs clamp: negative capacity
// serves nobody, an empty district has no unmet need (1000, so
// settlers are not repelled by services they do not yet need),
// over-provision saturates at 1000 instead of inflating utility
// past full satisfaction. All seven service needs are live
// from capacity (food/health/education/leisure/safety/
// transport/green-environment); housing is computed by the
// caller from occupancy (housing_need_milli).
struct DistrictServices {
  int64_t food_capacity = 0;
  int64_t health_capacity = 0;
  int64_t education_capacity = 0;
  int64_t leisure_capacity = 0;
  int64_t safety_capacity = 0;
  int64_t transport_capacity = 0;
  int64_t green_capacity = 0;  // parks/green space (environment)
};
inline int64_t service_coverage_milli(int64_t capacity,
                                      int64_t residents) {
  if (residents <= 0) return 1000;
  if (capacity <= 0) return 0;
  __int128 milli = static_cast<__int128>(capacity) * 1000 / residents;
  return milli > 1000 ? 1000 : static_cast<int64_t>(milli);
}

// Service quality tier for HUD/presentation (queue: quality
// tiers beyond raw capacity, step 1 = derived tier only; the
// tier does not feed utility yet -- that needs quality inputs
// such as staffing/condition, not just capacity). Tiers:
// 0 none (no capacity), 1 strained (coverage < 500),
// 2 basic (500..999), 3 full (coverage 1000, capacity below
// 150% of residents), 4 surplus (capacity >= 150% of
// residents, headroom for growth). Empty district: capacity
// present reads full (3), absent reads none (0) -- surplus is
// never claimed without residents to measure against.
// Hostile inputs clamp exactly like coverage.
inline int64_t service_quality_tier(int64_t capacity,
                                    int64_t residents) {
  if (capacity <= 0) return 0;
  if (residents <= 0) return 3;
  if (static_cast<__int128>(capacity) * 2 >=
      static_cast<__int128>(residents) * 3)
    return 4;
  const int64_t coverage =
      service_coverage_milli(capacity, residents);
  if (coverage >= 1000) return 3;
  if (coverage >= 500) return 2;
  return 1;
}
struct DistrictServiceTiers {
  int64_t food = 0;
  int64_t health = 0;
  int64_t education = 0;
  int64_t leisure = 0;
  int64_t safety = 0;
  int64_t transport = 0;
  int64_t environment = 0;
  // Bottleneck tier (minimum): the HUD warning figure.
  int64_t worst() const {
    int64_t w = food;
    w = health < w ? health : w;
    w = education < w ? education : w;
    w = leisure < w ? leisure : w;
    w = safety < w ? safety : w;
    w = transport < w ? transport : w;
    w = environment < w ? environment : w;
    return w;
  }
};
inline DistrictServiceTiers service_tiers_of(
    const DistrictServices& s, int64_t residents) {
  DistrictServiceTiers t;
  t.food = service_quality_tier(s.food_capacity, residents);
  t.health = service_quality_tier(s.health_capacity, residents);
  t.education =
      service_quality_tier(s.education_capacity, residents);
  t.leisure = service_quality_tier(s.leisure_capacity, residents);
  t.safety = service_quality_tier(s.safety_capacity, residents);
  t.transport =
      service_quality_tier(s.transport_capacity, residents);
  t.environment =
      service_quality_tier(s.green_capacity, residents);
  return t;
}

// Service staffing (ADR 0006 slice 1, derived, no new state):
// each service needs staff = ceil(capacity / residents served
// per staff member) [GT]; the district's employed pool staffs
// services in fixed priority order (health, education, safety,
// food, transport, leisure, green), so a jobs-poor district
// visibly under-staffs low-priority services first. Staffing
// ratio milliunits [0, 1000]; no capacity needs no staff and
// reads 1000 (neutral). Effective coverage scales raw coverage
// by (500 + staffing/2) / 1000: unstaffed services still
// deliver half, fully staffed deliver full. Pure integer math;
// hostile inputs clamp (negative capacity/pool = none).
struct DistrictStaffing {
  int64_t food = 1000;
  int64_t health = 1000;
  int64_t education = 1000;
  int64_t leisure = 1000;
  int64_t safety = 1000;
  int64_t transport = 1000;
  int64_t environment = 1000;
  int64_t worst() const {
    int64_t w = food;
    w = health < w ? health : w;
    w = education < w ? education : w;
    w = leisure < w ? leisure : w;
    w = safety < w ? safety : w;
    w = transport < w ? transport : w;
    w = environment < w ? environment : w;
    return w;
  }
};
inline DistrictStaffing service_staffing_of(
    const DistrictServices& s, int64_t employed_pool) {
  struct Slot { int64_t capacity; int64_t per_staff; int64_t* out; };
  DistrictStaffing st;
  Slot slots[7] = {
      {s.health_capacity, 50, &st.health},
      {s.education_capacity, 25, &st.education},
      {s.safety_capacity, 500, &st.safety},
      {s.food_capacity, 200, &st.food},
      {s.transport_capacity, 300, &st.transport},
      {s.leisure_capacity, 200, &st.leisure},
      {s.green_capacity, 500, &st.environment},
  };
  int64_t pool = employed_pool < 0 ? 0 : employed_pool;
  for (Slot& slot : slots) {
    if (slot.capacity <= 0) { *slot.out = 1000; continue; }
    __int128 needed =
        (static_cast<__int128>(slot.capacity) + slot.per_staff - 1) /
        slot.per_staff;
    const int64_t allocated =
        static_cast<__int128>(pool) < needed
            ? pool
            : static_cast<int64_t>(needed);
    *slot.out = static_cast<int64_t>(
        static_cast<__int128>(allocated) * 1000 / needed);
    pool -= allocated;
  }
  return st;
}
// Per-service condition state (ADR 0006 slice 2): milliunits
// [0, 1000] per service in DistrictServices order (food,
// health, education, leisure, safety, transport, green).
// New/migrated districts start at 1000 (as built).
struct DistrictCondition {
  std::array<int64_t, 7> v = {1000, 1000, 1000, 1000,
                              1000, 1000, 1000};
  int64_t worst() const {
    int64_t w = v[0];
    for (int64_t c : v) w = c < w ? c : w;
    return w;
  }
};
// Deficit austerity (ADR 0007 slice 5, derived from treasury,
// no new state): a city in deficit cannot fund full service
// delivery, so effective coverage scales by a factor that
// deepens with the debt [GT bands]: solvent 1000, debt up to
// 100k -> 750, up to 500k -> 500, beyond -> 250. Applied in
// needs/demography/tiers/summaries alike so HUD and sim agree.
inline int64_t deficit_austerity_milli(int64_t treasury) {
  if (treasury >= 0) return 1000;
  if (treasury >= -100'000) return 750;
  if (treasury >= -500'000) return 500;
  return 250;
}
inline int64_t effective_coverage_milli(int64_t capacity,
                                        int64_t residents,
                                        int64_t staffing_milli,
                                        int64_t condition_milli = 1000,
                                        int64_t austerity_milli = 1000) {
  const int64_t staff = staffing_milli < 0 ? 0
      : (staffing_milli > 1000 ? 1000 : staffing_milli);
  const int64_t raw = service_coverage_milli(capacity, residents);
  const int64_t staffed = static_cast<int64_t>(
      static_cast<__int128>(raw) * (500 + staff / 2) / 1000);
  const int64_t aust = austerity_milli < 0 ? 0
      : (austerity_milli > 1000 ? 1000 : austerity_milli);
  return static_cast<int64_t>(
      static_cast<__int128>(staffed) *
      condition_factor_milli(condition_milli) / 1000 * aust /
      1000);
}

// Effective service tiers (ADR 0006): same 0-4 scale as the
// capacity tiers, but read from effective (staffed) coverage,
// so an unstaffed full-capacity hospital reads basic (2), not
// full (3). Capacity tiers stay for HUD headroom; this is the
// delivered-quality figure. Surplus (4) still needs capacity
// >= 150% of residents and full effective coverage.
inline int64_t effective_service_tier(int64_t capacity,
                                      int64_t residents,
                                      int64_t staffing_milli,
                                      int64_t condition_milli = 1000,
                                      int64_t austerity_milli = 1000) {
  if (capacity <= 0) return 0;
  if (residents <= 0) return 3;
  const int64_t eff = effective_coverage_milli(
      capacity, residents, staffing_milli, condition_milli,
      austerity_milli);
  if (eff >= 1000)
    return static_cast<__int128>(capacity) * 2 >=
                   static_cast<__int128>(residents) * 3
               ? 4
               : 3;
  if (eff >= 500) return 2;
  return 1;
}
inline DistrictServiceTiers effective_service_tiers_of(
    const DistrictServices& s, int64_t residents,
    int64_t employed_pool,
    const DistrictCondition& condition = {},
    int64_t austerity_milli = 1000) {
  const DistrictStaffing st = service_staffing_of(s, employed_pool);
  DistrictServiceTiers t;
  t.food = effective_service_tier(s.food_capacity, residents, st.food, condition.v[0], austerity_milli);
  t.health =
      effective_service_tier(s.health_capacity, residents, st.health, condition.v[1], austerity_milli);
  t.education = effective_service_tier(s.education_capacity,
                                       residents, st.education,
                                       condition.v[2], austerity_milli);
  t.leisure =
      effective_service_tier(s.leisure_capacity, residents, st.leisure, condition.v[3], austerity_milli);
  t.safety =
      effective_service_tier(s.safety_capacity, residents, st.safety, condition.v[4], austerity_milli);
  t.transport = effective_service_tier(s.transport_capacity,
                                       residents, st.transport, condition.v[5], austerity_milli);
  t.environment =
      effective_service_tier(s.green_capacity, residents,
                             st.environment, condition.v[6], austerity_milli);
  return t;
}

// Per-district built state (ADR 0004): homes, jobs and service
// capacity per district as a SoA table like cohorts. Citywide
// totals are derived sums, never stored. Rows are unique by
// district id; reads sort by id so append order never affects
// hashes or results. Invariants: consistent lengths, district
// >= 0, all counts >= 0, no duplicate district rows.
struct DistrictTable {
  std::vector<int32_t> district;
  std::vector<int64_t> homes;
  std::vector<int64_t> jobs;
  std::vector<int64_t> food_capacity;
  std::vector<int64_t> health_capacity;
  std::vector<int64_t> education_capacity;
  std::vector<int64_t> leisure_capacity;
  std::vector<int64_t> safety_capacity;
  std::vector<int64_t> transport_capacity;
  std::vector<int64_t> green_capacity;
  std::vector<DistrictCondition> condition;  // ADR 0006 slice 2
  std::vector<int64_t> power_capacity;  // ADR 0010 slice 2
  std::vector<int64_t> water_capacity;
  std::vector<int64_t> transit_capacity;  // ADR 0016 slice 2
  std::vector<int64_t> goods_stock;  // ADR 0017 slice 2, milli
  std::vector<int32_t> grid_x;  // ADR 0013 slice 1: cell
  std::vector<int32_t> grid_y;  // position, spiral-assigned

  size_t size() const { return district.size(); }
  bool invariants_hold() const {
    if (homes.size() != size() || jobs.size() != size() ||
        food_capacity.size() != size() ||
        health_capacity.size() != size() ||
        education_capacity.size() != size() ||
        leisure_capacity.size() != size() ||
        safety_capacity.size() != size() ||
        transport_capacity.size() != size() ||
        green_capacity.size() != size() ||
        condition.size() != size() ||
        power_capacity.size() != size() ||
        water_capacity.size() != size() ||
        transit_capacity.size() != size() ||
        goods_stock.size() != size() ||
        grid_x.size() != size() || grid_y.size() != size())
      return false;
    for (size_t i = 0; i < size(); ++i) {
      if (district[i] < 0 || homes[i] < 0 || jobs[i] < 0 ||
          food_capacity[i] < 0 || health_capacity[i] < 0 ||
          education_capacity[i] < 0 || leisure_capacity[i] < 0 ||
          safety_capacity[i] < 0 || transport_capacity[i] < 0 ||
          green_capacity[i] < 0 || power_capacity[i] < 0 ||
          water_capacity[i] < 0 || transit_capacity[i] < 0 ||
          goods_stock[i] < 0 || goods_stock[i] > kGoodsStockCap)
        return false;
      for (int64_t c : condition[i].v)
        if (c < 0 || c > 1000) return false;
      for (size_t j = i + 1; j < size(); ++j) {
        if (district[j] == district[i]) return false;
        // ADR 0013: no two districts share a grid cell.
        if (grid_x[j] == grid_x[i] && grid_y[j] == grid_y[i])
          return false;
      }
    }
    return true;
  }
  // Index of district row, or size() when absent.
  size_t find(int32_t d) const {
    for (size_t i = 0; i < size(); ++i)
      if (district[i] == d) return i;
    return size();
  }
  size_t append_row(int32_t d) {
    // ADR 0013 slice 1: next spiral cell by creation order.
    const GridCell cell =
        spiral_cell(static_cast<int64_t>(size()));
    district.push_back(d);
    homes.push_back(0);
    jobs.push_back(0);
    food_capacity.push_back(0);
    health_capacity.push_back(0);
    education_capacity.push_back(0);
    leisure_capacity.push_back(0);
    safety_capacity.push_back(0);
    transport_capacity.push_back(0);
    green_capacity.push_back(0);
    condition.push_back(DistrictCondition{});
    power_capacity.push_back(0);
    water_capacity.push_back(0);
    transit_capacity.push_back(0);
    goods_stock.push_back(0);
    grid_x.push_back(cell.x);
    grid_y.push_back(cell.y);
    return size() - 1;
  }
  int64_t total_homes() const {
    __int128 t = 0;
    for (int64_t v : homes) t += v;
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  int64_t total_jobs() const {
    __int128 t = 0;
    for (int64_t v : jobs) t += v;
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  DistrictServices total_services() const {
    __int128 acc[7] = {};
    for (size_t i = 0; i < size(); ++i) {
      acc[0] += food_capacity[i];
      acc[1] += health_capacity[i];
      acc[2] += education_capacity[i];
      acc[3] += leisure_capacity[i];
      acc[4] += safety_capacity[i];
      acc[5] += transport_capacity[i];
      acc[6] += green_capacity[i];
    }
    auto sat = [](__int128 v) {
      return v > INT64_MAX ? INT64_MAX : static_cast<int64_t>(v);
    };
    return {sat(acc[0]), sat(acc[1]), sat(acc[2]), sat(acc[3]),
            sat(acc[4]), sat(acc[5]), sat(acc[6])};
  }
  DistrictServices services_of(size_t i) const {
    return {food_capacity[i], health_capacity[i],
            education_capacity[i], leisure_capacity[i],
            safety_capacity[i], transport_capacity[i],
            green_capacity[i]};
  }
  DistrictCondition condition_of(size_t i) const {
    return condition[i];
  }
  uint64_t state_hash() const { return hash_impl(6); }
  // Pre-goods table hash (snapshot v15 / AVDT v6).
  uint64_t state_hash_pre_goods() const {
    return hash_impl(5);
  }
  // Pre-transit table hash (snapshot v14 / AVDT v5).
  uint64_t state_hash_pre_transit() const {
    return hash_impl(4);
  }
  // Pre-position table hash (snapshot v13 / AVDT v4).
  uint64_t state_hash_pre_position() const {
    return hash_impl(3);
  }
  // Pre-utilities table hash (snapshot v9-v12 / AVDT v3).
  uint64_t state_hash_pre_utilities() const {
    return hash_impl(2);
  }
  // Pre-condition table hash (snapshot v6-v8 / AVDT v2);
  // only for verifying those payloads.
  uint64_t state_hash_pre_condition() const {
    return hash_impl(1);
  }
  // Snapshot-v5 table hash (before leisure/safety/transport/
  // green columns existed); only for verifying v5 payloads.
  uint64_t state_hash_v5() const { return hash_impl(0); }

 private:
  // mode 0=v5, 1=all capacities, 2=+condition, 3=+utilities,
  // 4=+grid position (ADR 0013), 5=+transit (ADR 0016),
  // 6=+goods stock (ADR 0017).
  uint64_t hash_impl(int mode) const {
    std::vector<size_t> order(size());
    for (size_t i = 0; i < size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      return district[a] < district[b];
    });
    uint64_t h = core::kHashSeed;
    for (size_t i : order) {
      h = core::hash_mix(h, static_cast<uint64_t>(district[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(homes[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(jobs[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(food_capacity[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(health_capacity[i]));
      h = core::hash_mix(
          h, static_cast<uint64_t>(education_capacity[i]));
      if (mode >= 1) {
        h = core::hash_mix(
            h, static_cast<uint64_t>(leisure_capacity[i]));
        h = core::hash_mix(h, static_cast<uint64_t>(safety_capacity[i]));
        h = core::hash_mix(
            h, static_cast<uint64_t>(transport_capacity[i]));
        h = core::hash_mix(h, static_cast<uint64_t>(green_capacity[i]));
      }
      if (mode >= 2)
        for (int64_t c : condition[i].v)
          h = core::hash_mix(h, static_cast<uint64_t>(c));
      if (mode >= 3) {
        h = core::hash_mix(
            h, static_cast<uint64_t>(power_capacity[i]));
        h = core::hash_mix(
            h, static_cast<uint64_t>(water_capacity[i]));
      }
      if (mode >= 4) {
        h = core::hash_mix(h, static_cast<uint64_t>(
            static_cast<uint32_t>(grid_x[i])));
        h = core::hash_mix(h, static_cast<uint64_t>(
            static_cast<uint32_t>(grid_y[i])));
      }
      if (mode >= 5)
        h = core::hash_mix(
            h, static_cast<uint64_t>(transit_capacity[i]));
      if (mode >= 6)
        h = core::hash_mix(
            h, static_cast<uint64_t>(goods_stock[i]));
    }
    return h;
  }
};

inline DistrictNeeds needs_from_services(int64_t housing_milli,
                                         const DistrictServices& s,
                                         int64_t residents) {
  DistrictNeeds n;
  n.housing = housing_milli;
  n.food = service_coverage_milli(s.food_capacity, residents);
  n.health = service_coverage_milli(s.health_capacity, residents);
  n.education = service_coverage_milli(s.education_capacity, residents);
  n.leisure = service_coverage_milli(s.leisure_capacity, residents);
  n.safety = service_coverage_milli(s.safety_capacity, residents);
  n.transport = service_coverage_milli(s.transport_capacity, residents);
  n.environment = service_coverage_milli(s.green_capacity, residents);
  return n;
}


// Needs from effective (staffed) coverage (ADR 0006 slice 1):
// same shape as needs_from_services, but each service need
// reads effective coverage given the district employed pool.
// Housing is untouched. This is what utility/migration read.
inline DistrictNeeds needs_from_services_staffed(
    int64_t housing_milli, const DistrictServices& s,
    int64_t residents, int64_t employed_pool,
    const DistrictCondition& condition = {},
    int64_t austerity_milli = 1000, int64_t homes = 0,
    int64_t jobs = 0, int64_t goods_stock = -1) {
  const DistrictStaffing st = service_staffing_of(s, employed_pool);
  DistrictNeeds n;
  n.housing = housing_milli;
  n.food = effective_coverage_milli(s.food_capacity, residents, st.food, condition.v[0], austerity_milli);
  // ADR 0017 slice 3: goods shortage drags delivered food.
  // goods_stock < 0 means "not modelled" (legacy callers).
  if (goods_stock >= 0)
    n.food = food_need_with_goods_milli(
        n.food, goods_cover_shortage_milli(goods_stock,
                                           residents));
  n.health =
      effective_coverage_milli(s.health_capacity, residents, st.health, condition.v[1], austerity_milli);
  n.education = effective_coverage_milli(s.education_capacity,
                                         residents, st.education, condition.v[2], austerity_milli);
  n.leisure =
      effective_coverage_milli(s.leisure_capacity, residents, st.leisure, condition.v[3], austerity_milli);
  n.safety =
      effective_coverage_milli(s.safety_capacity, residents, st.safety, condition.v[4], austerity_milli);
  n.transport = effective_coverage_milli(s.transport_capacity,
                                         residents, st.transport, condition.v[5], austerity_milli);
  // ADR 0011 slice 2: pollution (derived from homes/jobs/
  // green, nothing saved) drags the environment need.
  n.environment = environment_need_with_pollution(
      effective_coverage_milli(s.green_capacity, residents,
                               st.environment, condition.v[6],
                               austerity_milli),
      homes, jobs, s.green_capacity, residents);
  return n;
}


// Per-district summary for HUD/presentation: residents/employed
// from cohorts joined with built state, sorted by district id,
// union of both tables (a district with homes but no residents
// still appears). Utility is the same U_d the migration step
// uses (without the employment-opportunity term). Broken input
// table yields an empty result (fail closed).
struct DistrictSummary {
  int32_t district = 0;
  int64_t residents = 0;
  int64_t employed = 0;
  // Eligible workers at the participation rate and the
  // unemployed remainder (eligible - employed, floored at 0):
  // the HUD unemployment figure, derived, never stored.
  int64_t eligible_workers = 0;
  int64_t unemployed = 0;
  int64_t homes = 0;
  int64_t jobs = 0;
  DistrictServices services;
  DistrictServiceTiers service_tiers;
  // Delivered quality after staffing (ADR 0006), beside the
  // capacity tiers above.
  DistrictServiceTiers effective_tiers;
  DistrictStaffing staffing;
  DistrictCondition condition;  // ADR 0006 slice 2
  // Funded units under construction in this district
  // (ADR 0008), derived from the queue when supplied.
  int64_t queued_units = 0;
  // Age structure derived from cohort bands: children (0-1),
  // working age (2-4), retired (5); sums to residents.
  // dependency_per_mille = (children + retired) * 1000 /
  // working_age, capped at 10000; 0 for an empty district,
  // 10000 when dependents exist but nobody is working age.
  int64_t children = 0;
  int64_t working_age = 0;
  int64_t retired = 0;
  int64_t dependency_per_mille = 0;
  int64_t utility_milli = 500;
  int64_t power_capacity = 0;  // ADR 0010 slice 2
  int64_t water_capacity = 0;
  int64_t utility_factor_milli = 1000;
  // Slice 7d: raw power/water coverage milli (capacity vs
  // homes+jobs demand), derived for HUD hints; the floored
  // factor above hides which utility is short.
  int64_t power_milli = 1000;
  int64_t water_milli = 1000;
  int64_t pollution_milli = 0;    // ADR 0011 slice 2, derived
  int64_t environment_milli = 0;  // effective env after pollution
  int64_t employment_access_milli = 500;  // ADR 0012 slice 2
  int64_t land_value_milli = 0;   // ADR 0012 slice 2, derived
  int32_t grid_x = 0;  // ADR 0013 slice 1: district cell
  int32_t grid_y = 0;
  int64_t centrality_milli = 500;  // ADR 0013 slice 3, derived
  // ADR 0015 slice 2: commuter flows this district sends
  // out / receives in under the current jobs+eligible
  // reading, and congestion of (in+out) vs transport
  // capacity. Derived, no utility effect yet (slice 3).
  int64_t commuters_out = 0;
  int64_t commuters_in = 0;
  int64_t congestion_milli = 0;
  // ADR 0016 slices 2-3: transit capacity + derived
  // riders/crowding from commuters_out split; congestion
  // above is road congestion after the split and utility
  // pays road penalty + crowding penalty.
  int64_t transit_capacity = 0;
  int64_t transit_riders = 0;
  int64_t transit_crowding_milli = 0;
  // ADR 0017 slice 2: goods stock (milli) + derived cover
  // shortage: share of one month's demand the current stock
  // cannot cover [0,1000]; 0 when no residents. No utility
  // effect yet (slice 3).
  int64_t goods_stock = 0;
  int64_t goods_shortage_milli = 0;
  // ADR 0026 slice 6q: delivered needs this summary's
  // utility was computed from (derived, for HUD hints).
  DistrictNeeds needs;
};
// ADR 0013 slice 2: employment access from a home cell:
// every district's jobs discounted by commute distance
// (1000/(1+d) milli [GT]), summed in milli-jobs, per
// eligible worker, capped at 1000. Empty home district
// (no eligible, no reachable jobs) reads neutral 500, same
// founding rule as the local-only ADR 0012 reading; jobs
// reachable with nobody eligible reads full 1000. Derived,
// never stored; summary and Sim zoning demand share it.
inline int64_t employment_access_district_milli(
    const DistrictTable& districts, GridCell home,
    int64_t eligible) {
  __int128 weighted_milli_jobs = 0;
  for (size_t i = 0; i < districts.size(); ++i) {
    if (districts.jobs[i] <= 0) continue;
    const int64_t d = grid_distance(
        home, GridCell{districts.grid_x[i], districts.grid_y[i]});
    weighted_milli_jobs += static_cast<__int128>(districts.jobs[i]) *
                           commute_discount_milli(d);
  }
  if (eligible <= 0)
    return weighted_milli_jobs > 0 ? 1000 : 500;
  __int128 v = weighted_milli_jobs / eligible;
  return v > 1000 ? 1000 : static_cast<int64_t>(v);
}
// ADR 0013 slice 3: centrality of a home cell against the
// population-weighted city centre (residents per district
// from cohorts, position from DistrictTable, cohort-only
// districts at the summary default cell 0,0). Centre in
// milli-cells, integer only; an empty city reads neutral
// 500 everywhere. Summary and Sim zoning demand share it.
inline int64_t district_centrality_milli(
    const CohortTable& cohorts, const DistrictTable& districts,
    GridCell home) {
  __int128 total = 0, sx = 0, sy = 0;
  for (size_t i = 0; i < cohorts.size(); ++i) {
    if (cohorts.residents[i] <= 0) continue;
    const size_t row = districts.find(cohorts.district[i]);
    const int64_t gx =
        row < districts.size() ? districts.grid_x[row] : 0;
    const int64_t gy =
        row < districts.size() ? districts.grid_y[row] : 0;
    total += cohorts.residents[i];
    sx += static_cast<__int128>(cohorts.residents[i]) * gx;
    sy += static_cast<__int128>(cohorts.residents[i]) * gy;
  }
  if (total <= 0) return 500;
  const int64_t cx = static_cast<int64_t>(sx * 1000 / total);
  const int64_t cy = static_cast<int64_t>(sy * 1000 / total);
  int64_t dx = static_cast<int64_t>(home.x) * 1000 - cx;
  int64_t dy = static_cast<int64_t>(home.y) * 1000 - cy;
  if (dx < 0) dx = -dx;
  if (dy < 0) dy = -dy;
  return centrality_milli(dx + dy);
}
// ADR 0015 slice 2: pure commuter matrix reading. Mirrors
// assign_employment_districts exactly (local hires first,
// surplus jobs hire nearest home districts first, id
// tie-break) without mutating cohorts, so DistrictSummary
// and the assignment report share one source. Sorted by
// district id, union of cohort + built districts; broken
// tables yield empty (fail closed). Conservation:
// sum(out) == sum(in) == total commuters.
struct CommuterFlow {
  int32_t district = 0;
  int64_t commuters_out = 0;  // residents working elsewhere
  int64_t commuters_in = 0;   // workers arriving from elsewhere
  // Sum of take * Manhattan distance over outbound commuters
  // (ADR 0015 slice 3): average commute cells = this / out.
  int64_t commuter_cells_out = 0;
};
inline std::vector<CommuterFlow> commuter_flows(
    const CohortTable& table, const DistrictTable& districts) {
  std::vector<CommuterFlow> out;
  if (!table.invariants_hold() || !districts.invariants_hold())
    return out;
  std::vector<int32_t> ids;
  for (int32_t d : table.district)
    if (std::find(ids.begin(), ids.end(), d) == ids.end())
      ids.push_back(d);
  for (int32_t d : districts.district)
    if (std::find(ids.begin(), ids.end(), d) == ids.end())
      ids.push_back(d);
  std::sort(ids.begin(), ids.end());
  const size_t n = ids.size();
  std::vector<int64_t> eligible(n, 0), jobs(n, 0), remaining(n, 0);
  std::vector<GridCell> pos(n);
  for (size_t k = 0; k < n; ++k) {
    eligible[k] = cohort_eligible_workers(table, ids[k]);
    const size_t row = districts.find(ids[k]);
    jobs[k] = row < districts.size() ? districts.jobs[row] : 0;
    pos[k] = row < districts.size()
                 ? GridCell{districts.grid_x[row],
                            districts.grid_y[row]}
                 : spiral_cell(static_cast<int64_t>(k));
    const int64_t local = jobs[k] < eligible[k] ? jobs[k]
                                                : eligible[k];
    remaining[k] = eligible[k] - local;
    CommuterFlow f;
    f.district = ids[k];
    out.push_back(f);
  }
  for (size_t k = 0; k < n; ++k) {
    int64_t surplus = jobs[k] - (eligible[k] - remaining[k]);
    if (surplus <= 0) continue;
    std::vector<size_t> cand;
    for (size_t c = 0; c < n; ++c)
      if (c != k && remaining[c] > 0) cand.push_back(c);
    std::sort(cand.begin(), cand.end(), [&](size_t a, size_t b) {
      const int64_t da = grid_distance(pos[k], pos[a]);
      const int64_t db = grid_distance(pos[k], pos[b]);
      return da != db ? da < db : ids[a] < ids[b];
    });
    for (size_t c : cand) {
      if (surplus <= 0) break;
      const int64_t take =
          remaining[c] < surplus ? remaining[c] : surplus;
      remaining[c] -= take;
      surplus -= take;
      out[c].commuters_out += take;
      out[k].commuters_in += take;
      out[c].commuter_cells_out +=
          take * grid_distance(pos[k], pos[c]);
    }
  }
  return out;
}
// ADR 0015 slice 3: resident-weighted commute penalty for
// one district, in utility milli points [0, 300]. Base
// penalty from congestion ((in+out) vs transport capacity)
// + average outbound distance, scaled by the share of
// residents who commute out (permille, capped 1000), so a
// district where nobody commutes pays nothing and founding
// towns with local jobs are unaffected. Hostile/empty
// inputs read 0. Summary utility and Sim migration share it.
inline int64_t district_commute_penalty_milli(
    const CommuterFlow& flow, int64_t transport_capacity,
    int64_t residents, int64_t transit_capacity = 0) {
  if (residents <= 0 || flow.commuters_out <= 0) return 0;
  // ADR 0016 slice 3: this district's outbound commuters
  // split by mode first; only road riders load the road,
  // and transit riders pay the bounded crowding penalty
  // instead. No transit built -> identical to ADR 0015.
  const ModeSplit split =
      split_commuters(flow.commuters_out, transit_capacity);
  const int64_t congestion = congestion_milli(
      flow.commuters_in + split.road_riders, transport_capacity);
  const int64_t avg_cells =
      flow.commuters_out > 0
          ? flow.commuter_cells_out / flow.commuters_out
          : 0;
  const int64_t base =
      commute_utility_penalty_milli(congestion, avg_cells) +
      transit_crowding_penalty_milli(transit_crowding_milli(
          flow.commuters_out, transit_capacity));
  __int128 share = static_cast<__int128>(flow.commuters_out) *
                   1000 / residents;
  if (share > 1000) share = 1000;
  return static_cast<int64_t>(base * share / 1000);
}
inline std::vector<DistrictSummary> district_summaries(
    const CohortTable& cohorts, const DistrictTable& districts,
    int64_t austerity_milli = 1000,
    const ConstructionQueue* queue = nullptr) {
  std::vector<DistrictSummary> out;
  if (!cohorts.invariants_hold() || !districts.invariants_hold())
    return out;
  if (queue && !queue->invariants_hold()) return out;
  for (const auto& t : district_totals(cohorts)) {
    DistrictSummary d;
    d.district = t.district;
    d.residents = t.residents;
    d.employed = t.employed;
    out.push_back(d);
  }
  for (size_t i = 0; i < districts.size(); ++i) {
    auto it = std::find_if(out.begin(), out.end(), [&](const auto& d) {
      return d.district == districts.district[i];
    });
    if (it == out.end()) {
      DistrictSummary d;
      d.district = districts.district[i];
      out.push_back(d);
      it = out.end() - 1;
    }
    it->homes = districts.homes[i];
    it->jobs = districts.jobs[i];
    it->services = districts.services_of(i);
    it->condition = districts.condition_of(i);
    it->power_capacity = districts.power_capacity[i];
    it->water_capacity = districts.water_capacity[i];
    it->transit_capacity = districts.transit_capacity[i];
    it->goods_stock = districts.goods_stock[i];
    it->grid_x = districts.grid_x[i];
    it->grid_y = districts.grid_y[i];
  }
  if (queue)
    for (const ConstructionRow& r : queue->rows) {
      auto it = std::find_if(
          out.begin(), out.end(), [&](const auto& d) {
            return d.district == r.district;
          });
      if (it == out.end()) {
        DistrictSummary d;
        d.district = static_cast<int32_t>(r.district);
        out.push_back(d);
        it = out.end() - 1;
      }
      it->queued_units += r.units_total - r.units_done;
    }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.district < b.district;
  });
  for (auto& d : out) {
    // Eligible from age bands (ADR 0005 slice 2).
    d.eligible_workers = cohort_eligible_workers(cohorts, d.district);
    d.unemployed = d.eligible_workers > d.employed
                       ? d.eligible_workers - d.employed
                       : 0;
    d.goods_shortage_milli =
        goods_cover_shortage_milli(d.goods_stock, d.residents);
    const int64_t capacity = d.homes * 3;
    const int64_t housing =
        housing_need_milli(d.residents, capacity);
    for (size_t i = 0; i < cohorts.size(); ++i) {
      if (cohorts.district[i] != d.district) continue;
      if (cohorts.age_band[i] <= 1)
        d.children += cohorts.residents[i];
      else if (cohorts.age_band[i] <= 4)
        d.working_age += cohorts.residents[i];
      else
        d.retired += cohorts.residents[i];
    }
    if (d.working_age > 0) {
      __int128 dep = static_cast<__int128>(d.children + d.retired) *
                     1000 / d.working_age;
      d.dependency_per_mille = dep > 10000 ? 10000
                                           : static_cast<int64_t>(dep);
    } else if (d.children + d.retired > 0) {
      d.dependency_per_mille = 10000;
    }
    d.service_tiers = service_tiers_of(d.services, d.residents);
    d.effective_tiers = effective_service_tiers_of(
        d.services, d.residents, d.employed, d.condition,
        austerity_milli);
    d.staffing = service_staffing_of(d.services, d.employed);
    int64_t housing_serviced = housing;
    {
      auto clamp_u = [](int64_t v) {
        return v > kMaxUtilityUnits ? kMaxUtilityUnits : v;
      };
      const UtilityGate gate = utility_gate(
          clamp_u(d.homes), clamp_u(d.jobs),
          clamp_u(d.power_capacity), clamp_u(d.water_capacity));
      d.utility_factor_milli =
          gate.applied ? gate.factor_milli : 100;
      d.power_milli = gate.applied ? gate.power_milli : 0;
      d.water_milli = gate.applied ? gate.water_milli : 0;
      // ADR 0010 slice 3: summary utility reads the same
      // serviced housing need migration reads.
      housing_serviced =
          housing_need_with_utilities(housing, gate);
    }
    const DistrictNeeds needs = needs_from_services_staffed(
        housing_serviced, d.services, d.residents, d.employed,
        d.condition, austerity_milli, d.homes, d.jobs,
        d.goods_stock);
    d.needs = needs;
    d.environment_milli = needs.environment;
    d.pollution_milli =
        pollution_reading(d.homes, d.jobs,
                          d.services.green_capacity, d.residents)
            .pollution_milli;
    d.utility_milli = district_utility_milli_resident_weighted(
        needs, cohorts, d.district);
    // ADR 0012 slice 2: derived land value, same inputs the
    // zoning demand factor reads in Sim::monthly_step.
    d.employment_access_milli = employment_access_district_milli(
        districts, GridCell{d.grid_x, d.grid_y},
        d.eligible_workers);
    const int64_t util_clamped = d.utility_milli < 0
        ? 0
        : (d.utility_milli > 1000 ? 1000 : d.utility_milli);
    d.centrality_milli = district_centrality_milli(
        cohorts, districts, GridCell{d.grid_x, d.grid_y});
    const LandValueReading lv = land_value_reading(
        util_clamped, d.environment_milli,
        d.employment_access_milli, d.utility_factor_milli,
        d.centrality_milli);
    d.land_value_milli = lv.applied ? lv.value_milli : 0;
  }
  // ADR 0015 slice 2: commuter flows + congestion reading.
  for (const CommuterFlow& f : commuter_flows(cohorts, districts)) {
    auto it = std::find_if(out.begin(), out.end(), [&](const auto& d) {
      return d.district == f.district;
    });
    if (it == out.end()) continue;
    it->commuters_out = f.commuters_out;
    it->commuters_in = f.commuters_in;
    // ADR 0016 slice 3: summary congestion is road
    // congestion after the mode split (same reading the
    // utility penalty uses).
    it->congestion_milli = congestion_milli(
        f.commuters_in +
            split_commuters(f.commuters_out,
                            it->transit_capacity)
                .road_riders,
        it->services.transport_capacity);
    it->transit_riders = split_commuters(
        f.commuters_out, it->transit_capacity).transit_riders;
    it->transit_crowding_milli = transit_crowding_milli(
        f.commuters_out, it->transit_capacity);
    // ADR 0015 slice 3: summary utility is the same reading
    // migration uses (before employment/tax terms).
    it->utility_milli -= district_commute_penalty_milli(
        f, it->services.transport_capacity, it->residents,
        it->transit_capacity);
  }
  return out;
}

// Commuting-aware employment (plan Phase 4 precursor, ADR 0004
// follow-up): jobs first hire locally in their own district up
// to that district's participation cap; surplus jobs (a jobs
// district with few residents, an industrial zone) then hire
// commuters from other districts, distributed proportional to
// each home district's remaining eligible workers via
// largest-remainder. Exact conservation: assigned ==
// min(total_jobs, sum_d eligible_d from age bands) and
// assigned == local_assigned + commuters. Within a district,
// employed splits across cohorts proportional to residents.
// District iteration is sorted by id. ADR 0013 slice 2:
// surplus jobs hire distance-ordered -- each surplus
// district (id order) fills from the nearest home districts
// first (Manhattan cells, id tie-break), so nearer workers
// commute before farther ones; total assigned is unchanged.
// Positions come from DistrictTable; a cohort-only district
// with no built row falls back to its spiral cell by sorted
// index. Hostile inputs clamp; broken tables fail closed.
struct DistrictEmploymentResult {
  int64_t assigned = 0;
  int64_t local_assigned = 0;
  int64_t commuters = 0;
  bool applied = false;
  // ADR 0015 slice 2: per-district in/out, sorted by id;
  // sum(out) == sum(in) == commuters when applied.
  std::vector<CommuterFlow> flows;
};
inline DistrictEmploymentResult assign_employment_districts(
    CohortTable* table, const DistrictTable& districts) {
  DistrictEmploymentResult out;
  if (!table || !table->invariants_hold() ||
      !districts.invariants_hold())
    return out;
  // Sorted union of cohort districts and built-state rows.
  std::vector<int32_t> ids;
  for (int32_t d : table->district)
    if (std::find(ids.begin(), ids.end(), d) == ids.end())
      ids.push_back(d);
  for (int32_t d : districts.district)
    if (std::find(ids.begin(), ids.end(), d) == ids.end())
      ids.push_back(d);
  std::sort(ids.begin(), ids.end());
  const size_t n = ids.size();
  std::vector<int64_t> residents(n, 0), eligible(n, 0), jobs(n, 0),
      employed_d(n, 0), remaining(n, 0);
  for (size_t i = 0; i < table->size(); ++i) {
    const size_t k = static_cast<size_t>(std::lower_bound(
                         ids.begin(), ids.end(), table->district[i]) -
                     ids.begin());
    residents[k] += table->residents[i];
  }
  __int128 total_jobs = 0, total_eligible = 0;
  for (size_t k = 0; k < n; ++k) {
    eligible[k] = cohort_eligible_workers(*table, ids[k]);
    const size_t row = districts.find(ids[k]);
    jobs[k] = row < districts.size() ? districts.jobs[row] : 0;
    total_jobs += jobs[k];
    total_eligible += eligible[k];
    employed_d[k] = jobs[k] < eligible[k] ? jobs[k] : eligible[k];
    remaining[k] = eligible[k] - employed_d[k];
    out.local_assigned += employed_d[k];
  }
  __int128 target128 = total_jobs < total_eligible ? total_jobs
                                                   : total_eligible;
  if (target128 > INT64_MAX) return DistrictEmploymentResult{};
  const int64_t target = static_cast<int64_t>(target128);
  const int64_t commuter_total = target - out.local_assigned;
  if (commuter_total > 0) {
    std::vector<GridCell> pos(n);
    for (size_t k = 0; k < n; ++k) {
      const size_t row = districts.find(ids[k]);
      pos[k] = row < districts.size()
                   ? GridCell{districts.grid_x[row],
                              districts.grid_y[row]}
                   : spiral_cell(static_cast<int64_t>(k));
    }
    for (size_t k = 0; k < n && out.commuters < commuter_total;
         ++k) {
      int64_t surplus = jobs[k] - employed_d[k];
      if (surplus <= 0) continue;  // no unfilled jobs here
      std::vector<size_t> cand;
      for (size_t c = 0; c < n; ++c)
        if (c != k && remaining[c] > 0) cand.push_back(c);
      std::sort(cand.begin(), cand.end(), [&](size_t a, size_t b) {
        const int64_t da = grid_distance(pos[k], pos[a]);
        const int64_t db = grid_distance(pos[k], pos[b]);
        return da != db ? da < db : ids[a] < ids[b];
      });
      for (size_t c : cand) {
        if (surplus <= 0) break;
        const int64_t take =
            remaining[c] < surplus ? remaining[c] : surplus;
        employed_d[c] += take;
        remaining[c] -= take;
        surplus -= take;
        out.commuters += take;
      }
    }
    if (out.commuters != commuter_total) return out;
  }
  // Split each district's employed across its cohorts.
  std::vector<int64_t> new_employed(table->size(), 0);
  for (size_t k = 0; k < n; ++k) {
    std::vector<size_t> rows;
    std::vector<int64_t> weights;
    for (size_t i = 0; i < table->size(); ++i)
      if (table->district[i] == ids[k]) {
        rows.push_back(i);
        weights.push_back(table->residents[i]);
      }
    if (rows.empty()) continue;
    std::vector<int64_t> shares;
    if (!core::largest_remainder(employed_d[k], weights, &shares))
      return out;
    for (size_t j = 0; j < rows.size(); ++j)
      new_employed[rows[j]] = shares[j];
  }
  for (size_t i = 0; i < table->size(); ++i) {
    table->employed[i] = new_employed[i];
    out.assigned += new_employed[i];
  }
  out.flows = commuter_flows(*table, districts);
  int64_t flow_out = 0, flow_in = 0;
  for (const CommuterFlow& f : out.flows) {
    flow_out += f.commuters_out;
    flow_in += f.commuters_in;
  }
  out.applied = table->invariants_hold() && out.assigned == target &&
                out.assigned ==
                    out.local_assigned + out.commuters &&
                flow_out == out.commuters &&
                flow_in == out.commuters;
  return out;
}

// External migration for one district (plan 11.4): the same
// utility gap drives both flows against the outside account, so
// total_after == total_before + immigrants - emigrants exactly.
//   emigrants  ~ residents * base_out_per_mille/1000
//                * logistic(-kappa * (U_d - U_out))
//   immigrants ~ vacant_homes * rho_per_mille/1000 (rho <= 1)
//                * logistic(+kappa * (U_d - U_out))
// Immigration scales with vacant homes, not current population,
// so a brand-new empty district still receives its first
// residents (cohort appended on first arrival). utility_delta
// is (U_d - U_out) in milliunits, clamped to [-1000, 1000];
// kappa = 4 (x = 4 * delta), so a full-scale utility gap moves
// the logistic factor to ~0.018 / ~0.982. Stochastic rounding
// keyed by (seed, tick, cohort, process 7/8): deterministic and
// replayable. Emigrants take employed proportionally (floor,
// all when a cohort empties); immigrants arrive unemployed and
// the employment step assigns them. Immigrants never exceed
// vacant_homes. Negative district/vacant or a broken table move
// nobody (fail closed, table untouched).
struct MigrationResult {
  int64_t immigrants = 0;
  int64_t emigrants = 0;
  bool applied = false;
};
// Immigrant (age, income) distribution (ADR 0005 slice 3,
// placeholder [GT]): age shares per cent 10/15/35/25/10/5,
// income shares 20/25/30/15/10; joint weight is the outer
// product. Shares for `arrive` arrivals via largest-remainder
// over the 30 cells (index age*5+income) sum exactly to
// arrive; arrive <= 0 yields all zeros. Pure integer math.
inline std::array<int64_t, 30> immigrant_distribution_shares(
    int64_t arrive) {
  std::array<int64_t, 30> shares{};
  shares.fill(0);
  if (arrive <= 0) return shares;
  const int64_t age_share[6] = {10, 15, 35, 25, 10, 5};
  const int64_t income_share[5] = {20, 25, 30, 15, 10};
  std::vector<int64_t> weights;
  for (int a = 0; a < 6; ++a)
    for (int i = 0; i < 5; ++i)
      weights.push_back(age_share[a] * income_share[i]);
  std::vector<int64_t> split;
  if (!core::largest_remainder(arrive, weights, &split))
    return shares;
  for (size_t k = 0; k < 30; ++k) shares[k] = split[k];
  return shares;
}
inline MigrationResult external_migration(CohortTable* table,
                                          uint64_t seed, uint64_t tick,
                                          int32_t district,
                                          int64_t vacant_homes,
                                          int64_t utility_delta_milli,
                                          int64_t base_out_per_mille,
                                          int64_t rho_per_mille) {
  MigrationResult out;
  if (!table || district < 0 || vacant_homes < 0) return out;
  if (!table->invariants_hold()) return out;
  auto clamp1000 = [](int64_t v) {
    return v < 0 ? int64_t{0} : (v > 1000 ? int64_t{1000} : v);
  };
  const int64_t delta = utility_delta_milli < -1000 ? -1000
      : (utility_delta_milli > 1000 ? 1000 : utility_delta_milli);
  // x = kappa * delta, Q32.32: 4 * delta/1000.
  const int64_t x_raw = static_cast<int64_t>(
      (static_cast<__int128>(delta) * 4 << core::Fixed::kFracBits) / 1000);
  const core::Fixed in_factor =
      core::logistic_fixed(core::Fixed::from_raw(x_raw));
  const core::Fixed out_factor =
      core::logistic_fixed(core::Fixed::from_raw(-x_raw));
  const int64_t out_rate = clamp1000(base_out_per_mille);
  const int64_t rho = clamp1000(rho_per_mille);
  // Emigration first (frees homes before arrivals are counted
  // against the caller's vacant figure; cap stays vacant_homes).
  for (size_t i = 0; i < table->size(); ++i) {
    if (table->district[i] != district) continue;
    const int64_t before = table->residents[i];
    if (before == 0) continue;
    __int128 raw = static_cast<__int128>(before) * out_rate;
    raw = (raw << core::Fixed::kFracBits) / 1000;
    raw = raw * out_factor.raw >> core::Fixed::kFracBits;
    if (raw > INT64_MAX) raw = INT64_MAX;
    int64_t leave = core::stochastic_round(
        core::Fixed::from_raw(static_cast<int64_t>(raw)),
        core::rng_next(seed, tick * 0x100000001B3ull +
                                 static_cast<uint64_t>(i) * 4 + 7));
    if (leave > before) leave = before;
    if (leave == 0) continue;
    const int64_t emp = leave == before
        ? table->employed[i]
        : static_cast<int64_t>(static_cast<__int128>(table->employed[i]) *
                               leave / before);
    table->residents[i] -= leave;
    table->employed[i] -= emp;
    out.emigrants += leave;
  }
  // Immigration into the district's first cohort.
  __int128 raw_in = static_cast<__int128>(vacant_homes) * rho;
  raw_in = (raw_in << core::Fixed::kFracBits) / 1000;
  raw_in = raw_in * in_factor.raw >> core::Fixed::kFracBits;
  if (raw_in > INT64_MAX) raw_in = INT64_MAX;
  int64_t arrive = core::stochastic_round(
      core::Fixed::from_raw(static_cast<int64_t>(raw_in)),
      core::rng_next(seed, tick * 0x100000001B3ull +
                               static_cast<uint64_t>(district) * 4 + 8));
  if (arrive > vacant_homes) arrive = vacant_homes;
  if (arrive > 0) {
    // Immigrants arrive distributed over (age, income) cells
    // (ADR 0005 slice 3), not proportional to current mix:
    // each non-zero cell finds its existing cohort row or
    // appends one in fixed cell order, so repeated months
    // never duplicate a cell row. Exact total (subject to
    // the per-cohort cap, as before).
    const std::array<int64_t, 30> shares =
        immigrant_distribution_shares(arrive);
    int64_t placed = 0;
    for (int32_t age = 0; age < 6; ++age) {
      for (int32_t inc = 0; inc < 5; ++inc) {
        const int64_t share = shares[age * 5 + inc];
        if (share <= 0) continue;
        size_t idx = table->size();
        for (size_t i = 0; i < table->size(); ++i)
          if (table->district[i] == district &&
              table->age_band[i] == age &&
              table->income_band[i] == inc) {
            idx = i;
            break;
          }
        if (idx == table->size()) {
          table->append_row(district, age, inc);
          idx = table->size() - 1;
        }
        __int128 after =
            static_cast<__int128>(table->residents[idx]) + share;
        int64_t add = share;
        if (after > kMaxCohortResidents)
          add = static_cast<int64_t>(kMaxCohortResidents -
                                     table->residents[idx]);
        if (add < 0) add = 0;
        table->residents[idx] += add;
        placed += add;
      }
    }
    out.immigrants = placed;
  }
  out.applied = table->invariants_hold();
  return out;
}

// Monthly wage income (plan 11.4, first step): each cohort's
// income column is set to employed * wage_per_worker (Q32.32
// raw), the input to disposable income / utility once taxes and
// housing costs land. Wage is a single placeholder rate until
// sector x education wages exist. Exact integer product with
// saturation at INT64_MAX (never wraps negative, invariant
// income >= 0 preserved); negative wage clamps to 0. Returns
// total income raw, saturated likewise. Broken table: untouched,
// returns 0 (fail closed).
inline int64_t assign_income(CohortTable* table,
                             int64_t wage_raw_per_worker) {
  if (!table || !table->invariants_hold()) return 0;
  const int64_t wage = wage_raw_per_worker < 0 ? 0 : wage_raw_per_worker;
  __int128 total = 0;
  for (size_t i = 0; i < table->size(); ++i) {
    __int128 inc = static_cast<__int128>(table->employed[i]) * wage;
    if (inc > INT64_MAX) inc = INT64_MAX;
    table->income[i] = static_cast<int64_t>(inc);
    total += inc;
  }
  return total > INT64_MAX ? INT64_MAX : static_cast<int64_t>(total);
}

}  // namespace astivale::sim
