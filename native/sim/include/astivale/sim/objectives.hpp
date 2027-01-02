#pragma once
// ADR 0020 slices 1+3: city objectives pure core + tracker. Milestones
// give the player readable goals (master plan: readable
// causality) without touching sim state: evaluation is a
// pure function of population/treasury/utility, derived on
// demand, never saved. Thresholds are [GT] placeholders
// tuned at final; rewards are presentation-only for now
// (no treasury grant until balance evidence exists).
#include <cstdint>

namespace astivale::sim {

struct ObjectiveDef {
  int32_t id;
  int64_t population_at_least;  // 0 = not required
  int64_t treasury_at_least;    // INT64_MIN-ish = not required
  int64_t utility_milli_at_least;  // 0 = not required
};

inline constexpr ObjectiveDef kObjectives[] = {
    {1, 1000, -9000000000LL, 0},     // first thousand residents
    {2, 5000, 0, 0},                 // solvent town
    {3, 10000, 0, 600},              // content city
    {4, 50000, 0, 600},              // vertical-slice city
    {5, 100000, 0, 650},             // large city
    {6, 500000, 0, 650},             // metropolis
    {7, 1000000, 0, 700},            // megacity
};
inline constexpr int64_t kObjectiveCount =
    static_cast<int64_t>(sizeof(kObjectives) / sizeof(kObjectives[0]));

struct ObjectiveProgress {
  int64_t completed = 0;       // objectives fully met
  int32_t next_id = 0;         // 0 = all complete
  int64_t next_population_gap = 0;
  int64_t next_treasury_gap = 0;
  int64_t next_utility_gap = 0;
  // Slice 4: bottleneck progress toward the next objective,
  // permille 0..1000 (1000 when all complete). Minimum over
  // required conditions, so the HUD percent never overstates
  // readiness; treasury solvency (>= 0) is binary.
  int64_t next_progress_permille = 1000;
};

// Hostile inputs (negative population/utility) clamp to 0;
// treasury may legitimately be negative (debt).
inline ObjectiveProgress evaluate_objectives(
    int64_t population, int64_t treasury,
    int64_t utility_milli) {
  if (population < 0) population = 0;
  if (utility_milli < 0) utility_milli = 0;
  if (utility_milli > 1000) utility_milli = 1000;
  ObjectiveProgress out;
  for (const ObjectiveDef& o : kObjectives) {
    const bool met = population >= o.population_at_least &&
                     treasury >= o.treasury_at_least &&
                     utility_milli >= o.utility_milli_at_least;
    if (met) {
      ++out.completed;
      continue;
    }
    if (out.next_id == 0) {
      out.next_id = o.id;
      out.next_population_gap =
          o.population_at_least > population
              ? o.population_at_least - population : 0;
      out.next_treasury_gap =
          o.treasury_at_least > treasury
              ? o.treasury_at_least - treasury : 0;
      out.next_utility_gap =
          o.utility_milli_at_least > utility_milli
              ? o.utility_milli_at_least - utility_milli : 0;
      int64_t progress = 1000;
      if (o.population_at_least > 0) {
        const int64_t have = population < o.population_at_least
            ? population : o.population_at_least;
        const int64_t r = have * 1000 / o.population_at_least;
        if (r < progress) progress = r;
      }
      if (o.treasury_at_least > -9000000000LL &&
          treasury < o.treasury_at_least)
        progress = 0;
      if (o.utility_milli_at_least > 0) {
        const int64_t have =
            utility_milli < o.utility_milli_at_least
                ? utility_milli : o.utility_milli_at_least;
        const int64_t r = have * 1000 / o.utility_milli_at_least;
        if (r < progress) progress = r;
      }
      out.next_progress_permille = progress;
    }
  }
  return out;
}

// Slice 3: completion announcements. Thresholds are monotone,
// so the met set is always a prefix and completed count maps
// to ids 1..completed. The first observation only sets the
// baseline (loading a mature city never spams toasts); later
// growth past the announced high-water mark announces each
// new id once. Regression (e.g. treasury going negative)
// never re-announces when the objective is re-met.
struct ObjectiveTracker {
  int64_t announced = -1;  // -1 = no baseline yet
  // Returns how many objectives newly completed; their ids
  // are (previous announced + 1 .. completed).
  int64_t observe(int64_t completed) {
    if (completed < 0) completed = 0;
    if (completed > kObjectiveCount) completed = kObjectiveCount;
    if (announced < 0) {
      announced = completed;
      return 0;
    }
    if (completed <= announced) return 0;
    const int64_t newly = completed - announced;
    announced = completed;
    return newly;
  }
};

}  // namespace astivale::sim
