#pragma once
// ADR 0026 slice 1: expansion-district pure core. Founding
// districts 0+1 exist from city creation; district n >= 2 is
// founded by the player once the city outgrows its land.
// Eligibility and cost are pure functions of (district count,
// population, treasury) so HUD, Sim command handling and
// tests share one rule; nothing here mutates state.
// Thresholds/costs are [GT] until playtest.
#include <cstdint>
#include <cstdio>
#include <string>

namespace astivale::sim {

// Hard cap: bench/snapshot sizing assumes <= 64 districts.
inline constexpr int64_t kMaxDistricts = 64;
// District 2 unlocks at objective 1 (1k residents); each
// further district needs another 1k residents [GT], so land
// pressure tracks population instead of a fixed gate.
inline constexpr int64_t kExpansionPopPerDistrict = 1000;
// Founding cost scales with district index: district n
// costs 50k * (n - 1) [GT] (district 2 = 50k, about a
// tenth of the 500k founding treasury; objective grants
// 25k/125k/250k pace early expansion).
inline constexpr int64_t kExpansionBaseCost = 50000;

struct ExpansionQuote {
  int64_t next_district = -1;   // id that would be created
  int64_t population_needed = 0;
  int64_t cost = 0;
  bool eligible = false;        // pop gate + cap only
  bool affordable = false;      // treasury covers cost
};

// Hostile inputs clamp: negative count/population read as
// the founding state; treasury may be negative (debt) and
// then nothing is affordable (expansion never into deficit,
// matching construction ADR 0007 slice 3).
inline ExpansionQuote expansion_quote(int64_t district_count,
                                      int64_t population,
                                      int64_t treasury) {
  if (district_count < 2) district_count = 2;
  if (population < 0) population = 0;
  ExpansionQuote q;
  q.next_district = district_count;
  q.population_needed =
      kExpansionPopPerDistrict * (district_count - 1);
  q.cost = kExpansionBaseCost * (district_count - 1);
  q.eligible = district_count < kMaxDistricts &&
               population >= q.population_needed;
  q.affordable = treasury >= q.cost;
  return q;
}

// ADR 0026 slice 3b: one HUD/log line for the expansion
// gate, shared by the shell overlay and smoke logcat so
// both show the same numbers the Sim will enforce.
inline std::string expansion_line(int64_t district_count,
                                  int64_t population,
                                  int64_t treasury) {
  const ExpansionQuote q =
      expansion_quote(district_count, population, treasury);
  char buf[160];
  if (district_count >= kMaxDistricts) {
    std::snprintf(buf, sizeof(buf),
                  "expansion: district cap %lld reached",
                  static_cast<long long>(kMaxDistricts));
  } else {
    std::snprintf(
        buf, sizeof(buf),
        "expansion: next D%lld need pop %lld (have %lld) "
        "cost %lld eligible=%d affordable=%d",
        static_cast<long long>(q.next_district),
        static_cast<long long>(q.population_needed),
        static_cast<long long>(population < 0 ? 0 : population),
        static_cast<long long>(q.cost), q.eligible ? 1 : 0,
        q.affordable ? 1 : 0);
  }
  return buf;
}

// ADR 0026 slice 5: empty-district seeding guidance. A
// freshly founded district has no residents and silently
// stays dead until the player seeds it; the district info
// line appends what is still missing (homes, jobs, any
// service capacity) while residents == 0. Pure function of
// the summary numbers; negative inputs read as zero, an
// inhabited or fully seeded district gets no hint.
inline std::string district_seed_hint(int64_t residents,
                                      int64_t homes,
                                      int64_t jobs,
                                      int64_t service_capacity) {
  if (residents > 0) return "";
  std::string missing;
  auto add = [&missing](const char* what) {
    if (!missing.empty()) missing += "+";
    missing += what;
  };
  if (homes <= 0) add("homes");
  if (jobs <= 0) add("jobs");
  if (service_capacity <= 0) add("services");
  if (missing.empty()) return " hint=seeded-waiting-residents";
  return " hint=build-" + missing;
}

}  // namespace astivale::sim
