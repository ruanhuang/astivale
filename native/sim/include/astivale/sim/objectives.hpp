#pragma once
// ADR 0020 slices 1+3: city objectives pure core + tracker. Milestones
// give the player readable goals (master plan: readable
// causality) without touching sim state: evaluation is a
// pure function of population/treasury/utility, derived on
// demand, never saved. Thresholds are [GT] placeholders
// tuned at final; rewards are presentation-only for now
// (no treasury grant until balance evidence exists).
#include <array>
#include <cstdint>
#include <string>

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

// Slice 5a: one-time treasury grant pure core (design in
// ADR 0020 slice 5). Amount per objective is [GT] 25 per
// milestone resident, capped at 500000 (the founding
// treasury) so late milestones cannot dwarf the economy.
// Payment is a function of the persisted paid high-water
// mark only: objectives at or below the mark never pay
// again (anti-farm on regression/re-meet), and the mark
// never moves backwards. Wiring (snapshot v20 paid mark +
// monthly payment in Sim) is slice 5b; nothing pays yet.
inline constexpr int64_t kObjectiveGrantPerResident = 25;
inline constexpr int64_t kObjectiveGrantCap = 500000;

inline int64_t objective_grant_for_id(int64_t id) {
  for (const ObjectiveDef& o : kObjectives) {
    if (o.id != id) continue;
    const int64_t raw =
        o.population_at_least * kObjectiveGrantPerResident;
    return raw < kObjectiveGrantCap ? raw
                                    : kObjectiveGrantCap;
  }
  return 0;  // unknown id pays nothing, fail closed
}

struct ObjectiveGrantDue {
  int64_t amount = 0;
  int64_t new_paid = 0;  // paid mark after payment
};

inline ObjectiveGrantDue objective_grant_due(
    int64_t paid, int64_t completed) {
  if (paid < 0) paid = 0;
  if (paid > kObjectiveCount) paid = kObjectiveCount;
  if (completed < 0) completed = 0;
  if (completed > kObjectiveCount) completed = kObjectiveCount;
  ObjectiveGrantDue out;
  out.new_paid = paid;
  if (completed <= paid) return out;
  for (int64_t id = paid + 1; id <= completed; ++id)
    out.amount += objective_grant_for_id(id);
  out.new_paid = completed;
  return out;
}

// Toast packing (slice 5c): one JNI long carries the
// completed id (low byte) and its grant, so Kotlin shows
// "+N" without duplicating the grant table. Unknown ids
// pack to 0 (no toast), fail closed.
inline int64_t objective_toast_pack(int64_t id) {
  const int64_t grant = objective_grant_for_id(id);
  if (grant <= 0 || id <= 0 || id > 255) return 0;
  return id | (grant << 8);
}

// Slice 6m (ADR 0026): services-dilution signal. The
// shell-start probe showed resident-weighted utility
// diluting 865 -> 426 by month 36 with no service
// builds, crossing objective 3's 600 floor at month
// 10 while the next objective (2, pop-only) showed
// no utility gap. The objective line appends this
// hint so the decay is actionable when it happens,
// not discovered two objectives later. Gated on
// population >= 1000 so a founding/empty city (utility
// undefined at 0 residents) never shows it.
inline std::string utility_dilution_hint(
    int64_t population, int64_t utility_milli) {
  if (population < 1000) return "";
  if (utility_milli < 0) utility_milli = 0;
  if (utility_milli >= 600) return "";
  return " hint=build-services";
}

// Slice 6q (ADR 0026): name the weakest services. The
// 6p decomposition showed seeded districts carry zero
// leisure/safety/transport/green capacity (the seed
// bundle builds only food/health/education), capping
// utility near 450 however much of the built three is
// added -- a bare build-services hint is not
// actionable. Given citywide resident-weighted needs
// (food, health, education, leisure, safety,
// transport, green), append up to three weakest below
// 400 milli, weakest first, ties in table order.
inline std::string utility_dilution_hint_named(
    int64_t population, int64_t utility_milli,
    const std::array<int64_t, 7>& needs,
    int64_t power_milli = 1000,
    int64_t water_milli = 1000,
    int64_t worst_condition_milli = 1000,
    int64_t housing_milli = 0,
    int64_t worst_staffing_milli = 1000) {
  const std::string base =
      utility_dilution_hint(population, utility_milli);
  if (base.empty()) return base;
  // Slice 7d: power/water coverage joins the weakest
  // list. Housing need already scales by worse utility
  // coverage, so a district short on power reads as
  // weak housing with no named cause; naming power/
  // water makes the fix (build capacity) actionable.
  static const char* kNames[9] = {
      "food", "health", "education", "leisure",
      "safety", "transport", "green", "power", "water"};
  const int64_t values[9] = {needs[0], needs[1], needs[2],
                             needs[3], needs[4], needs[5],
                             needs[6], power_milli,
                             water_milli};
  int order[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
  for (int i = 0; i < 9; ++i)
    for (int j = i + 1; j < 9; ++j)
      if (values[order[j]] < values[order[i]]) {
        const int tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
      }
  std::string out = base;
  int named = 0;
  for (int i = 0; i < 9 && named < 3; ++i) {
    if (values[order[i]] >= 400) break;
    out += named == 0 ? ":" : "+";
    out += kNames[order[i]];
    ++named;
  }
  // Slice 7g: maintenance leg. The 7f twin showed one
  // full maintenance round holding utility 699 vs 588
  // control -- condition decay, not capacity, was the
  // decisive leg, yet no hint named it (condition
  // factor floors at 500, so it never reads as a weak
  // need). Worst built-service condition below 700
  // (factor < 850, ~25 months of transport wear)
  // appends a maintain hint beside build-services.
  if (worst_condition_milli < 700)
    out += " hint=maintain-services";
  // Slice 7m: pacing leg. The 7k/7l twins showed
  // uniform growth rounds decaying utility under 600
  // however large, while pacing homes/jobs and
  // oversizing services held 928 at 83k pop. When
  // housing is already strong (>=700, occupancy need
  // met) yet named services are weak (<400), growth
  // is outpacing services: say so, so the player
  // slows homes and builds services first.
  if (housing_milli >= 700 && named > 0)
    out += " hint=pace-growth";
  // Slice 7t: staffing leg. The 7s twin showed doubling
  // food capacity backfiring (utility 911 vs 914) because
  // the shared employed pool dilutes across oversized
  // capacity -- building more of a weak service can make
  // it weaker. Worst built-service staffing below 500
  // (delivery factor < 750) appends a staff hint: the fix
  // is jobs/eligible workers or pacing capacity, not
  // more capacity. Unbuilt services read 1000, so the
  // raw minimum is the built worst.
  if (worst_staffing_milli < 500)
    out += " hint=staff-services";
  return out;
}

// Slice 8i: levy trade-off hint. The 8g/8h megacity
// twins showed levy >= 10/home trading growth for
// treasury at scale (pop 664534 vs 1081053 paced at
// 10/home) while the founding A/B (8e) showed almost
// no cost -- a player who raised the levy early gets
// no signal when it starts binding. Above 50000
// residents (migration-driven growth, admin-overhead
// threshold) and levy >= 10/home, name the trade-off
// on the objective line. Pure, fail-closed on hostile
// inputs.
inline std::string levy_burden_hint(
    int64_t population,
    int64_t property_tax_milli_per_home) {
  if (population < 50000) return "";
  if (property_tax_milli_per_home < 10000) return "";
  return " hint=levy-slows-growth";
}

}  // namespace astivale::sim
