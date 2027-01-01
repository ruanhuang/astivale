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
    int64_t utility_factor_milli) {
  LandValueReading out;
  for (int64_t v : {utility_milli, environment_milli,
                    employment_access_milli,
                    utility_factor_milli})
    if (v < 0 || v > 1000) return out;
  out.applied = true;
  const int64_t raw = utility_milli * 6 / 10 +
                      environment_milli * 5 / 10 +
                      employment_access_milli * 4 / 10 +
                      utility_factor_milli * 3 / 10 - 300;
  out.value_milli = raw < 0 ? 0 : (raw > 2000 ? 2000 : raw);
  return out;
}

}  // namespace astivale::sim
