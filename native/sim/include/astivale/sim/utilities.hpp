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

// Housing need under utilities (ADR 0010 slice 3): a vacant
// home without power/water is worth less to a migrant than a
// serviced one. The vacant-share housing need s_k scales by
// 250 + 750 * worse_coverage / 1000 [GT]: full coverage
// keeps it, zero coverage keeps a quarter (people still move
// into unserviced housing, just reluctantly), half coverage
// keeps 625/1000. Uses raw worse coverage, not the floored
// development factor. Hostile input fails closed to 0.
inline int64_t housing_need_with_utilities(int64_t housing_milli,
                                           const UtilityGate& gate) {
  if (!gate.applied || housing_milli < 0 || housing_milli > 1000)
    return 0;
  const int64_t worse = gate.power_milli < gate.water_milli
                            ? gate.power_milli
                            : gate.water_milli;
  const int64_t scale_milli = 250 + 750 * worse / 1000;
  return housing_milli * scale_milli / 1000;
}

}  // namespace astivale::sim
