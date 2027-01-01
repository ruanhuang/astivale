#pragma once
#include <cstdint>

namespace astivale::sim {

// Service condition core (ADR 0006 slice 2, pure, no state
// yet): each built service has a condition in milliunits
// [0, 1000] that decays monthly and is restored by paid
// maintenance from the city treasury (ADR 0007). Service
// order matches DistrictServices: food, health, education,
// leisure, safety, transport, green. Decay rates are
// placeholders [GT] per month. Effective coverage will
// multiply by (500 + condition/2) / 1000, like staffing:
// a ruined service still delivers half, never zero.
inline constexpr int kConditionServiceCount = 7;
inline constexpr int64_t kConditionDecayPerMonth[7] = {
    8,   // food
    6,   // health
    5,   // education
    10,  // leisure
    7,   // safety
    12,  // transport (wear)
    4,   // green
};

inline int64_t clamp_condition(int64_t condition_milli) {
  return condition_milli < 0 ? 0
         : (condition_milli > 1000 ? 1000 : condition_milli);
}

// One month of decay. Invalid service index -> -1 (fail
// closed; caller must not store it).
inline int64_t condition_after_month(int64_t condition_milli,
                                     int service_index) {
  if (service_index < 0 ||
      service_index >= kConditionServiceCount)
    return -1;
  const int64_t after =
      clamp_condition(condition_milli) -
      kConditionDecayPerMonth[service_index];
  return after < 0 ? 0 : after;
}

inline int64_t condition_factor_milli(int64_t condition_milli) {
  return 500 + clamp_condition(condition_milli) / 2;
}

// Money cost to restore `points` milliunits of condition on
// a service of the given capacity: ceil(capacity * points /
// 1000) [GT]. Negative inputs cost 0.
inline int64_t maintenance_cost(int64_t capacity, int64_t points) {
  if (capacity <= 0 || points <= 0) return 0;
  const __int128 v =
      static_cast<__int128>(capacity) * points;
  const __int128 cost = (v + 999) / 1000;
  return cost > int64_t{4'000'000'000'000LL}
             ? int64_t{4'000'000'000'000LL}
             : static_cast<int64_t>(cost);
}

struct MaintenanceResult {
  int64_t condition_after = 0;
  int64_t points_restored = 0;
  int64_t spent = 0;
  bool applied = false;
};

// Spend up to `budget` money restoring condition, never past
// 1000 and never spending more than the budget. No capacity
// (nothing built) or no budget: applied, nothing changes.
// Negative capacity/budget: fail closed, applied=false.
inline MaintenanceResult apply_maintenance(int64_t condition_milli,
                                           int64_t capacity,
                                           int64_t budget) {
  MaintenanceResult out;
  out.condition_after = clamp_condition(condition_milli);
  if (capacity < 0 || budget < 0) return out;
  out.applied = true;
  if (capacity == 0 || budget == 0) return out;
  const int64_t missing = 1000 - out.condition_after;
  if (missing == 0) return out;
  __int128 affordable =
      static_cast<__int128>(budget) * 1000 / capacity;
  int64_t points = affordable > missing
                       ? missing
                       : static_cast<int64_t>(affordable);
  out.points_restored = points;
  out.spent = maintenance_cost(capacity, points);
  out.condition_after += points;
  return out;
}

}  // namespace astivale::sim
