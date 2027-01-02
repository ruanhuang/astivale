#pragma once
#include <cstdint>

namespace astivale::sim {

// Pollution core (ADR 0011 slices 1-2, ADR 0026 slice 8c;
// derived, no saved state). Jobs emit, green capacity
// absorbs. Dimensionless so it reads the same at any
// district size: industrial share = jobs / (homes + jobs)
// in milliunits, green coverage = green capacity vs
// residents capped at 1000 (same shape as service
// coverage). Pollution = industrial share scaled by
// (1000 - green_coverage/2 - surplus_bonus) / 1000 [GT]:
// full green coverage halves pollution, and a park-heavy
// district (green capacity beyond 5x residents) absorbs
// further -- bonus grows linearly to 250 at green >= 8x
// residents (slice 8c: before this, green past full
// coverage bought nothing, so environment capped at 875
// when jobs == homes with no player lever; a deliberate
// park-heavy build now lifts that ceiling to 938, still
// never erasing industry. The 5x threshold keeps routine
// service sizing on the old curve [GT]).
// Environment need s_k = green coverage minus half the
// pollution, clamped [0, 1000] [GT]. All rates hypotheses
// until playtest. Hostile input fails closed:
// applied=false, figures 0.
inline constexpr int64_t kMaxPollutionUnits =
    int64_t{4'000'000'000LL};

struct PollutionReading {
  bool applied = false;
  int64_t industrial_share_milli = 0;
  int64_t green_coverage_milli = 0;
  int64_t pollution_milli = 0;
  int64_t environment_milli = 0;
};

inline PollutionReading pollution_reading(int64_t homes,
                                          int64_t jobs,
                                          int64_t green_capacity,
                                          int64_t residents) {
  PollutionReading out;
  for (int64_t v : {homes, jobs, green_capacity, residents})
    if (v < 0 || v > kMaxPollutionUnits) return out;
  out.applied = true;
  const int64_t built = homes + jobs;
  out.industrial_share_milli =
      built > 0 ? static_cast<int64_t>(
                      static_cast<__int128>(jobs) * 1000 / built)
                : 0;
  if (residents == 0) {
    out.green_coverage_milli = green_capacity > 0 ? 1000 : 0;
  } else {
    __int128 cov = static_cast<__int128>(green_capacity) *
                   1000 / residents;
    out.green_coverage_milli =
        cov > 1000 ? 1000 : static_cast<int64_t>(cov);
  }
  int64_t surplus_bonus = 0;
  if (residents > 0 &&
      static_cast<__int128>(green_capacity) >
          static_cast<__int128>(residents) * 5) {
    // (ratio_milli - 5000) / 12, capped at 250 (ratio 8000).
    __int128 bonus = (static_cast<__int128>(green_capacity) *
                          1000 / residents -
                      5000) /
                     12;
    surplus_bonus = bonus > 250 ? 250
                                : static_cast<int64_t>(bonus);
  }
  out.pollution_milli = static_cast<int64_t>(
      static_cast<__int128>(out.industrial_share_milli) *
      (1000 - out.green_coverage_milli / 2 - surplus_bonus) /
      1000);
  const int64_t env =
      out.green_coverage_milli - out.pollution_milli / 2;
  out.environment_milli = env < 0 ? 0 : (env > 1000 ? 1000 : env);
  return out;
}

// ADR 0011 slice 2: fold pollution into an already
// effective (staffed/condition/austerity) environment
// need: env - pollution/2 clamped [0,1000] [GT]. Hostile
// reading fails closed to 0 environment (never a bonus).
inline int64_t environment_need_with_pollution(
    int64_t effective_environment_milli, int64_t homes,
    int64_t jobs, int64_t green_capacity, int64_t residents) {
  const PollutionReading r =
      pollution_reading(homes, jobs, green_capacity, residents);
  if (!r.applied) return 0;
  const int64_t env =
      effective_environment_milli - r.pollution_milli / 2;
  return env < 0 ? 0 : (env > 1000 ? 1000 : env);
}

}  // namespace astivale::sim
