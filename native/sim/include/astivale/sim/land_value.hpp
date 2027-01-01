#pragma once
#include <cstdint>

namespace astivale::sim {

// Land value pure core (ADR 0012 slice 1; derived, no
// saved state). Milliunits [0, 2000], 1000 = neutral:
// value = utility*0.6 + environment*0.5 + employment
// access*0.4 + utility factor*0.3 - 300, all milliunit
// inputs [0, 1000] (utility may be the resident-weighted
// U_d), exact integer arithmetic, weights [GT] until
// playtest. Hostile input fails closed: applied=false.
struct LandValueReading {
  bool applied = false;
  int64_t value_milli = 0;
};

inline LandValueReading land_value_reading(
    int64_t utility_milli, int64_t environment_milli,
    int64_t employment_access_milli,
    int64_t utility_factor_milli,
    int64_t centrality_milli = 500) {
  LandValueReading out;
  for (int64_t v : {utility_milli, environment_milli,
                    employment_access_milli,
                    utility_factor_milli, centrality_milli})
    if (v < 0 || v > 1000) return out;
  out.applied = true;
  // ADR 0013 slice 3: centrality shifts value by
  // (centrality-500)/5 [GT]: +100 at the centre, -100 far
  // out, neutral 500 leaves the ADR 0012 reading unchanged.
  const int64_t raw = utility_milli * 6 / 10 +
                      environment_milli * 5 / 10 +
                      employment_access_milli * 4 / 10 +
                      utility_factor_milli * 3 / 10 - 300 +
                      (centrality_milli - 500) / 5;
  out.value_milli = raw < 0 ? 0 : (raw > 2000 ? 2000 : raw);
  return out;
}

// Employment access input for land value (ADR 0012 slice 2):
// jobs per eligible worker in milliunits, capped at 1000.
// No eligible workers but jobs present reads full access; an
// empty district reads neutral 500 so founding land is not
// priced as blighted. Hostile negatives clamp to 0.
inline int64_t employment_access_milli(int64_t jobs,
                                       int64_t eligible) {
  if (jobs < 0) jobs = 0;
  if (eligible < 0) eligible = 0;
  if (eligible == 0) return jobs > 0 ? 1000 : 500;
  __int128 v = static_cast<__int128>(jobs) * 1000 / eligible;
  return v > 1000 ? 1000 : static_cast<int64_t>(v);
}

// Zoning-demand factor from land value (ADR 0012 slice 2):
// 500 + value/2 milliunits [GT], so value 0 halves demand,
// neutral-priced 1000 leaves it unchanged and the 2000 cap
// raises it 1.5x. Desirable districts fill first; blighted
// ones still develop, never hard-stall. Input clamps.
inline int64_t land_value_demand_factor_milli(
    int64_t value_milli) {
  if (value_milli < 0) value_milli = 0;
  if (value_milli > 2000) value_milli = 2000;
  return 500 + value_milli / 2;
}

// Property-levy factor from land value (ADR 0012 slice 3):
// same band as demand [GT] -- value 1000 pays the flat
// policy rate, 0 pays half, 2000 pays 1.5x -- so location
// is priced in revenue exactly as in development speed.
inline int64_t land_value_levy_factor_milli(
    int64_t value_milli) {
  return land_value_demand_factor_milli(value_milli);
}

}  // namespace astivale::sim
