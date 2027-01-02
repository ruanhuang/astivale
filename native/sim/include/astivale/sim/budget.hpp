#pragma once
#include <cstdint>
#include "astivale/sim/cohorts.hpp"

namespace astivale::sim {

// City budget core (ADR 0007 slice 1, pure, no state yet):
// monthly income tax on wage income minus service upkeep per
// unit of built capacity. Money is whole units (int64);
// wage income arrives Q32.32 raw and is floored to units
// before tax. Rates are placeholders [GT]: 10% income tax;
// upkeep per capacity unit per month health 3, education 2,
// transport 2, food/leisure/safety/green 1, plus 1 per home
// and per job (infrastructure maintenance). Balance saturates
// at +/-4e12 so hostile state can never overflow; a negative
// balance is a deficit (debt), reported, never hidden.
// Broken district table -> applied=false, figures zero.
struct BudgetPolicy {
  int64_t income_tax_per_mille = 100;
  // Property levy per home per month in milliunits
  // (1000 = 1.0/home, ADR 0007 slice 7 policy knob).
  int64_t property_tax_milli_per_home = 1000;
};
struct BudgetMonth {
  int64_t tax_revenue = 0;       // income tax only
  int64_t property_tax = 0;      // per-home levy, see below
  int64_t upkeep = 0;
  int64_t debt_interest = 0;  // on negative balance, slice 5
  int64_t fare_revenue = 0;   // transit fares, ADR 0016 s4
  int64_t admin_overhead = 0;  // scale sink, slice 7x
  int64_t net = 0;
  int64_t balance_after = 0;
  bool deficit = false;
  bool applied = false;
};
inline constexpr int64_t kMaxBalance = int64_t{4'000'000'000'000LL};

// Transit fare per rider per month [GT] (ADR 0016 slice
// 4): a full service (riders == capacity) earns 3 against
// upkeep 2 per capacity unit, so well-used transit roughly
// pays its running cost; empty capacity still costs.
inline constexpr int64_t kTransitFarePerRider = 3;
// Admin overhead (slice 7x, scale sink [GT]): running a
// large city costs per resident above a threshold --
// 36/resident/month above 50000 residents, zero at or
// below, so the founding town and small cities pay
// nothing (upkeep raises were rejected for sinking
// them, ADR 0007). Sized from the 7w megacity audit:
// at 1081053 residents monthly net was +51.9M
// (~48/resident) on revenue 70.9M vs upkeep 19.1M, so
// 48/resident drove treasury down after cycle 15
// under full construction and 24 left +75M/cycle
// surplus; 36 leaves net +14.7M/month and treasury
// growing ~+6M/cycle at cycle 24 -- binding late,
// never deficit on the paced path.
// Property-levy migration burden (slice 8l extraction of
// the sim.cpp inline, curve accepted [GT] after the
// 8g/8h twins: levy trades growth for treasury at
// scale). Rate is milli/home/month: burden = rate/20
// up to the old 10/home cap (500), then saturates
// +1 per 160 milli to 750 at the 50/home cap, so the
// lever stays usable instead of forbidding growth.
// Hostile rates clamp to [0, 50000]; every valid rate
// keeps its exact prior burden.
inline int64_t levy_burden_milli(int64_t rate_milli_per_home) {
  const int64_t r = rate_milli_per_home < 0 ? 0
      : (rate_milli_per_home > 50000 ? 50000
                                     : rate_milli_per_home);
  return r <= 10000 ? r / 20 : 500 + (r - 10000) / 160;
}
// Slice 8w income-scaled levy burden probe (pure, NOT
// wired: 8d sketch measured before any sim change).
// Reference wage income 1500 units/home/month [GT]
// (placeholder wage) reproduces the 8l curve exactly;
// richer homes feel half, poorer homes double (factor
// clamped [500,2000] permille, burden capped 1000).
// Zero/negative income = poorest band; hostile rates
// clamp through levy_burden_milli. Wiring waits for a
// play probe showing the flat curve too blunt (8l).
inline int64_t levy_burden_income_scaled_milli(
    int64_t rate_milli_per_home,
    int64_t income_milli_per_home) {
  const int64_t base = levy_burden_milli(rate_milli_per_home);
  if (base == 0) return 0;
  int64_t factor = 2000;
  if (income_milli_per_home > 0) {
    __int128 f = static_cast<__int128>(1500000) * 1000 /
                 income_milli_per_home;
    factor = f < 500 ? 500 : (f > 2000 ? 2000
                                       : static_cast<int64_t>(f));
  }
  const int64_t scaled = base * factor / 1000;
  return scaled > 1000 ? 1000 : scaled;
}
inline constexpr int64_t kAdminThresholdResidents = 50'000;
inline constexpr int64_t kAdminPerResident = 36;
inline int64_t admin_overhead_for(int64_t population) {
  if (population <= kAdminThresholdResidents) return 0;
  __int128 v = static_cast<__int128>(
                   population - kAdminThresholdResidents) *
               kAdminPerResident;
  return v > kMaxBalance ? kMaxBalance
                         : static_cast<int64_t>(v);
}
inline BudgetMonth monthly_budget(
    int64_t balance, int64_t total_income_raw,
    const DistrictTable& districts, BudgetPolicy policy = {},
    const std::vector<int64_t>* land_values_milli = nullptr,
    int64_t transit_riders = 0, int64_t population = 0) {
  BudgetMonth out;
  if (!districts.invariants_hold()) return out;
  const int64_t tax_pm = policy.income_tax_per_mille < 0
      ? 0
      : (policy.income_tax_per_mille > 1000
             ? 1000
             : policy.income_tax_per_mille);
  const __int128 income_units =
      total_income_raw > 0
          ? static_cast<__int128>(total_income_raw >> 32)
          : 0;
  __int128 tax = income_units * tax_pm / 1000;
  // Property tax (ADR 0007 slices 4+7): levy per home per
  // month at the policy rate (default 1000 milli = 1/home
  // [GT], clamped [0, 50000] since slice 8e), due even
  // when homes stand
  // empty (charged on built housing, like upkeep). Floored
  // once on the citywide total, exact and deterministic.
  const int64_t prop_milli = policy.property_tax_milli_per_home < 0
      ? 0
      : (policy.property_tax_milli_per_home > 50000
             ? 50000
             : policy.property_tax_milli_per_home);
  // ADR 0012 slice 3: when per-district land values are
  // supplied (aligned with districts rows), each district's
  // levy scales by its land-value band around the flat
  // rate; floored once on the citywide total. Absent or
  // misaligned values keep the flat levy (fail neutral,
  // never fail closed on revenue).
  __int128 property_tax = 0;
  if (land_values_milli &&
      land_values_milli->size() == districts.size()) {
    __int128 weighted = 0;
    for (size_t i = 0; i < districts.size(); ++i)
      weighted += static_cast<__int128>(districts.homes[i]) *
                  prop_milli *
                  land_value_levy_factor_milli(
                      (*land_values_milli)[i]);
    property_tax = weighted / 1000000;
  } else {
    __int128 homes_total = 0;
    for (size_t i = 0; i < districts.size(); ++i)
      homes_total += districts.homes[i];
    property_tax = homes_total * prop_milli / 1000;
  }
  __int128 upkeep = 0;
  for (size_t i = 0; i < districts.size(); ++i) {
    upkeep += static_cast<__int128>(districts.homes[i]) +
              districts.jobs[i] + districts.food_capacity[i] +
              3 * static_cast<__int128>(districts.health_capacity[i]) +
              2 * static_cast<__int128>(
                      districts.education_capacity[i]) +
              districts.leisure_capacity[i] +
              districts.safety_capacity[i] +
              2 * static_cast<__int128>(
                      districts.transport_capacity[i]) +
              districts.green_capacity[i] +
              districts.power_capacity[i] +
              districts.water_capacity[i] +
              2 * static_cast<__int128>(
                      districts.transit_capacity[i]);
  }
  auto clamp_money = [](__int128 v) {
    if (v > kMaxBalance) return kMaxBalance;
    if (v < -kMaxBalance) return -kMaxBalance;
    return static_cast<int64_t>(v);
  };
  // Debt interest (ADR 0007 slice 5): 5 per mille per month
  // [GT] on a negative opening balance, so a deficit left
  // alone deepens visibly instead of sitting free. Solvent
  // cities pay none; interest is reported separately.
  __int128 interest = balance < 0
      ? -static_cast<__int128>(clamp_money(balance)) * 5 / 1000
      : 0;
  out.debt_interest = clamp_money(interest);
  out.tax_revenue = clamp_money(tax);
  out.property_tax = clamp_money(property_tax);
  out.upkeep = clamp_money(upkeep);
  const __int128 fares =
      transit_riders > 0
          ? static_cast<__int128>(transit_riders) *
                kTransitFarePerRider
          : 0;
  out.fare_revenue = clamp_money(fares);
  const __int128 admin = admin_overhead_for(population);
  out.admin_overhead = clamp_money(admin);
  out.net = clamp_money(tax + property_tax + fares - upkeep -
                        interest - admin);
  out.balance_after = clamp_money(
      static_cast<__int128>(clamp_money(balance)) + tax +
      property_tax + fares - upkeep - interest - admin);
  out.deficit = out.balance_after < 0;
  out.applied = true;
  return out;
}

// Construction costs (ADR 0007 slice 3, pure): building one
// unit of homes/jobs/service capacity costs treasury money;
// demolition (negative amount) is free and refunds nothing
// (slice 1: no salvage). Unit costs [GT] scale with upkeep
// class (x5 since 2027-01-02): homes 20, jobs 30, food
// 15, health 60, education 40, leisure 25, safety 35,
// transport 45, green 10, power 40, water 30, transit 55. A build the
// treasury cannot fully fund builds only the affordable
// whole units (partial build, exact spend, never into
// deficit); the caller reports built vs requested so the
// shortfall is visible, never silent. Costs raised x5
// 2027-01-02 (ADR 0026 slice 6f evidence: at x1 a whole
// district seed cost under one month of surplus, so
// money never bound after founding; upkeep raises were
// rejected because they sink the founding town).
// Founding treasury
// [GT] is the starting grant a new city builds from.
inline constexpr int64_t kFoundingTreasury = 500'000;
struct ConstructionQuote {
  int64_t unit_cost = 0;
  int64_t built = 0;      // whole units actually built
  int64_t spent = 0;      // built * unit_cost, exact
  bool fully_funded = false;
};
// kind: 0 homes, 1 jobs, 2..8 services, 9 power, 10 water,
// 11 transit (ADR 0016; same
// order as DistrictTable capacity fields / condition v[]).
inline int64_t construction_unit_cost(int kind) {
  static constexpr int64_t kUnitCost[12] = {20, 30, 15, 60, 40, 25,
                                            35, 45, 10, 40, 30, 55};
  return kind < 0 || kind > 11 ? 0 : kUnitCost[kind];
}
inline ConstructionQuote construction_quote(int kind,
                                            int64_t requested,
                                            int64_t treasury) {
  ConstructionQuote q;
  if (kind < 0 || kind > 11 || requested <= 0) return q;
  q.unit_cost = construction_unit_cost(kind);
  const int64_t funds = treasury > 0 ? treasury : 0;
  const int64_t affordable = funds / q.unit_cost;
  q.built = requested < affordable ? requested : affordable;
  q.spent = q.built * q.unit_cost;
  q.fully_funded = q.built == requested;
  return q;
}

// Salvage (ADR 0007 slice 6, pure): demolishing built units
// refunds one quarter of the unit construction cost per
// actually-demolished unit [GT], floored. Refund < cost, so
// build-demolish cycles always lose money. Hostile kinds or
// non-positive counts refund nothing.
inline int64_t salvage_refund(int kind, int64_t demolished) {
  if (kind < 0 || kind > 11 || demolished <= 0) return 0;
  __int128 refund = static_cast<__int128>(demolished) *
                    construction_unit_cost(kind) / 4;
  return refund > kMaxBalance ? kMaxBalance
                              : static_cast<int64_t>(refund);
}

// Cancellation refund (ADR 0008 slice 3, pure): cancelling a
// queued build refunds 3/4 of the unbuilt units' cost [GT]
// (1/4 cancellation fee, floored); completed units stay and
// refund nothing, so build-cancel cycles always lose money.
inline int64_t cancellation_refund(int kind,
                                   int64_t unbuilt) {
  if (kind < 0 || kind > 11 || unbuilt <= 0) return 0;
  __int128 refund = static_cast<__int128>(unbuilt) *
                    construction_unit_cost(kind) * 3 / 4;
  return refund > kMaxBalance ? kMaxBalance
                              : static_cast<int64_t>(refund);
}

}  // namespace astivale::sim
