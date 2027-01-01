#pragma once
#include <cstdint>

namespace astivale::sim {

// Utilities pure core (ADR 0010 slice 1; no Sim state yet).
// Power/water capacity gates zoning development: coverage
// is capacity vs built demand (one demand unit per home
// and per job [GT]), and the development factor is the
// worse of the two coverages with a floor so an unpowered
// district creeps instead of hard-stalling forever. All
// rates are hypotheses [GT] until playtest. Hostile input
// fails closed: applied=false, factor 0.
inline constexpr int64_t kMaxUtilityUnits =
    int64_t{4'000'000'000LL};
// Development factor floor at zero coverage [GT]: growth
// slows to a tenth, never fully stops, so a player who
// zones before building utilities is not soft-locked.
inline constexpr int64_t kUtilityFactorFloorMilli = 100;

struct UtilityGate {
  bool applied = false;
  int64_t demand_units = 0;    // homes + jobs
  int64_t power_milli = 0;     // coverage 0..1000
  int64_t water_milli = 0;     // coverage 0..1000
  int64_t factor_milli = 0;    // development multiplier
};

inline UtilityGate utility_gate(int64_t homes, int64_t jobs,
                                int64_t power_capacity,
                                int64_t water_capacity) {
  UtilityGate out;
  for (int64_t v : {homes, jobs, power_capacity,
                    water_capacity})
    if (v < 0 || v > kMaxUtilityUnits) return out;
  out.applied = true;
  out.demand_units = homes + jobs;
  auto coverage = [&out](int64_t capacity) {
    if (out.demand_units == 0) return int64_t{1000};
    __int128 milli = static_cast<__int128>(capacity) *
                     1000 / out.demand_units;
    return milli > 1000 ? int64_t{1000}
                        : static_cast<int64_t>(milli);
  };
  out.power_milli = coverage(power_capacity);
  out.water_milli = coverage(water_capacity);
  const int64_t worse = out.power_milli < out.water_milli
                            ? out.power_milli
                            : out.water_milli;
  out.factor_milli = worse < kUtilityFactorFloorMilli
                         ? kUtilityFactorFloorMilli
                         : worse;
  return out;
}

}  // namespace astivale::sim
