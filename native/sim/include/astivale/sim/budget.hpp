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
};
struct BudgetMonth {
  int64_t tax_revenue = 0;
  int64_t upkeep = 0;
  int64_t net = 0;
  int64_t balance_after = 0;
  bool deficit = false;
  bool applied = false;
};
inline constexpr int64_t kMaxBalance = int64_t{4'000'000'000'000LL};

inline BudgetMonth monthly_budget(int64_t balance,
                                  int64_t total_income_raw,
                                  const DistrictTable& districts,
                                  BudgetPolicy policy = {}) {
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
              districts.green_capacity[i];
  }
  auto clamp_money = [](__int128 v) {
    if (v > kMaxBalance) return kMaxBalance;
    if (v < -kMaxBalance) return -kMaxBalance;
    return static_cast<int64_t>(v);
  };
  out.tax_revenue = clamp_money(tax);
  out.upkeep = clamp_money(upkeep);
  out.net = clamp_money(tax - upkeep);
  out.balance_after = clamp_money(
      static_cast<__int128>(clamp_money(balance)) + tax - upkeep);
  out.deficit = out.balance_after < 0;
  out.applied = true;
  return out;
}

}  // namespace astivale::sim
