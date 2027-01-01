#pragma once
#include <cstddef>
#include <cstdint>
#include <algorithm>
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
// on every device. Per-group weights w_k(group) land with the
// socio-economic cohort bands; one weight set until then.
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
inline int64_t district_utility_milli(const DistrictNeeds& n) {
  auto clamp = [](int64_t v) {
    return v < 0 ? int64_t{0} : (v > 1000 ? int64_t{1000} : v);
  };
  // Weights per mille: housing dominates (a city people cannot
  // live in attracts nobody), then food/health/education.
  __int128 acc = static_cast<__int128>(clamp(n.housing)) * 250 +
                 static_cast<__int128>(clamp(n.food)) * 150 +
                 static_cast<__int128>(clamp(n.health)) * 125 +
                 static_cast<__int128>(clamp(n.education)) * 125 +
                 static_cast<__int128>(clamp(n.leisure)) * 75 +
                 static_cast<__int128>(clamp(n.safety)) * 100 +
                 static_cast<__int128>(clamp(n.transport)) * 100 +
                 static_cast<__int128>(clamp(n.environment)) * 75;
  return static_cast<int64_t>(acc / 1000);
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
// caller from vacant share.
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

  size_t size() const { return district.size(); }
  bool invariants_hold() const {
    if (homes.size() != size() || jobs.size() != size() ||
        food_capacity.size() != size() ||
        health_capacity.size() != size() ||
        education_capacity.size() != size() ||
        leisure_capacity.size() != size() ||
        safety_capacity.size() != size() ||
        transport_capacity.size() != size() ||
        green_capacity.size() != size())
      return false;
    for (size_t i = 0; i < size(); ++i) {
      if (district[i] < 0 || homes[i] < 0 || jobs[i] < 0 ||
          food_capacity[i] < 0 || health_capacity[i] < 0 ||
          education_capacity[i] < 0 || leisure_capacity[i] < 0 ||
          safety_capacity[i] < 0 || transport_capacity[i] < 0 ||
          green_capacity[i] < 0)
        return false;
      for (size_t j = i + 1; j < size(); ++j)
        if (district[j] == district[i]) return false;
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
  uint64_t state_hash() const { return hash_impl(true); }
  // Snapshot-v5 table hash (before leisure/safety/transport/
  // green columns existed); only for verifying v5 payloads.
  uint64_t state_hash_v5() const { return hash_impl(false); }

 private:
  uint64_t hash_impl(bool all_fields) const {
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
      if (all_fields) {
        h = core::hash_mix(
            h, static_cast<uint64_t>(leisure_capacity[i]));
        h = core::hash_mix(h, static_cast<uint64_t>(safety_capacity[i]));
        h = core::hash_mix(
            h, static_cast<uint64_t>(transport_capacity[i]));
        h = core::hash_mix(h, static_cast<uint64_t>(green_capacity[i]));
      }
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
  int64_t utility_milli = 500;
};
inline std::vector<DistrictSummary> district_summaries(
    const CohortTable& cohorts, const DistrictTable& districts) {
  std::vector<DistrictSummary> out;
  if (!cohorts.invariants_hold() || !districts.invariants_hold())
    return out;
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
    const int64_t capacity = d.homes * 3;
    const int64_t vacant =
        capacity > d.residents ? capacity - d.residents : 0;
    const int64_t housing = capacity > 0
        ? static_cast<int64_t>(static_cast<__int128>(vacant) * 1000 /
                               capacity)
        : 0;
    d.utility_milli = district_utility_milli(
        needs_from_services(housing, d.services, d.residents));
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
// District iteration is sorted by id, so append order never
// changes the result. No distance/travel-time cost yet: that
// lands with mesoscopic traffic flow; until then a surplus job
// anywhere can hire a commuter from anywhere. Hostile inputs
// clamp; broken tables fail closed untouched.
struct DistrictEmploymentResult {
  int64_t assigned = 0;
  int64_t local_assigned = 0;
  int64_t commuters = 0;
  bool applied = false;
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
    std::vector<int64_t> shares;
    if (!core::largest_remainder(commuter_total, remaining, &shares))
      return out;
    for (size_t k = 0; k < n; ++k) {
      // Share never exceeds remaining: commuter_total <= sum of
      // remaining, and largest-remainder adds at most 1 over the
      // proportional floor, which is <= remaining when ratio <= 1
      // (equal only at ratio 1, where the floor is exact).
      employed_d[k] += shares[k];
    }
    out.commuters = commuter_total;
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
  out.applied = table->invariants_hold() && out.assigned == target &&
                out.assigned ==
                    out.local_assigned + out.commuters;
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
    // Immigrants split across the district's existing cohorts
    // proportional to residents (largest-remainder, exact), so
    // the cohort mix is preserved instead of piling everyone
    // into the first cohort; age/income-band distribution
    // replaces the weights when bands land (plan 11.4). A new
    // or all-empty district appends/uses its first cohort.
    std::vector<size_t> rows;
    std::vector<int64_t> weights;
    for (size_t i = 0; i < table->size(); ++i)
      if (table->district[i] == district) {
        rows.push_back(i);
        weights.push_back(table->residents[i]);
      }
    if (rows.empty()) {
      table->append_row(district);
      rows.push_back(table->size() - 1);
      weights.push_back(0);
    }
    std::vector<int64_t> shares(rows.size(), 0);
    __int128 wsum = 0;
    for (int64_t w : weights) wsum += w;
    if (wsum > 0) {
      if (!core::largest_remainder(arrive, weights, &shares))
        shares.assign(rows.size(), 0);
    } else {
      shares[0] = arrive;
    }
    int64_t placed = 0;
    for (size_t j = 0; j < rows.size(); ++j) {
      __int128 after =
          static_cast<__int128>(table->residents[rows[j]]) + shares[j];
      int64_t add = shares[j];
      if (after > kMaxCohortResidents)
        add = static_cast<int64_t>(kMaxCohortResidents -
                                   table->residents[rows[j]]);
      if (add < 0) add = 0;
      table->residents[rows[j]] += add;
      placed += add;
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
