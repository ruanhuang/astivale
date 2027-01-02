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

#include "astivale/sim/hud.hpp"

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
// Slice 6d appends an action hint: slice 6c proved a
// seeded city asymptotes below the next pop gate, so
// "need pop N" alone reads as wait; when founding is
// affordable but not yet eligible the line must say to
// grow by building. The other three states name their
// own next action; the cap line stays hint-free.
inline std::string expansion_line(
    int64_t district_count, int64_t population,
    int64_t treasury, HudLang lang = HudLang::kEn) {
  const bool vi = lang == HudLang::kVi;
  const ExpansionQuote q =
      expansion_quote(district_count, population, treasury);
  char buf[160];
  if (district_count >= kMaxDistricts) {
    std::snprintf(
        buf, sizeof(buf),
        vi ? "mở rộng: đã đạt trần %lld quận"
           : "expansion: district cap %lld reached",
        static_cast<long long>(kMaxDistricts));
  } else {
    const char* hint =
        q.eligible && q.affordable
            ? "found-now"
            : q.eligible ? "save-for-founding"
            : q.affordable ? "grow-build-homes+jobs"
                           : "grow-and-save";
    // Slice 8p: compact counts (cost 50k); pop gates
    // under 10000 stay exact for smoke greps.
    std::snprintf(
        buf, sizeof(buf),
        vi ? "mở rộng: quận D%lld cần %s dân (có %s) "
             "chi phí %s eligible=%d affordable=%d "
             "hint=%s"
           : "expansion: next D%lld need pop %s (have %s) "
             "cost %s eligible=%d affordable=%d hint=%s",
        static_cast<long long>(q.next_district),
        format_compact(q.population_needed).c_str(),
        format_compact(population < 0 ? 0 : population)
            .c_str(),
        format_compact(q.cost).c_str(),
        q.eligible ? 1 : 0, q.affordable ? 1 : 0, hint);
  }
  return buf;
}

// ADR 0026 slice 5: empty-district seeding guidance. A
// freshly founded district has no residents and silently
// stays dead until the player seeds it; the district info
// line appends what is still missing (homes, jobs, any
// service capacity) while residents == 0. Queued
// construction counts as on its way (slice 5b): a piece
// only in the queue reads "building-...", never re-asked
// as "build-...", so the hint narrows the moment the
// player orders it. Pure function of the summary numbers;
// negative inputs read as zero. A district counts as
// inhabited for seeding only above kSeedMaxResidents:
// the first homes completing can pull in a resident or
// two before the player seeds (emulator CI 53267796864:
// D2 pop=1 blocked the seed tap entirely), and one
// resident must not strand an otherwise empty district.
inline constexpr int64_t kSeedMaxResidents = 100;
inline std::string district_seed_hint(int64_t residents,
                                      int64_t homes,
                                      int64_t jobs,
                                      int64_t service_capacity,
                                      int64_t queued_homes = 0,
                                      int64_t queued_jobs = 0,
                                      int64_t queued_services = 0) {
  if (residents > kSeedMaxResidents) return "";
  std::string missing, building;
  auto add = [](std::string& list, const char* what) {
    if (!list.empty()) list += "+";
    list += what;
  };
  auto piece = [&](int64_t built, int64_t queued,
                   const char* what) {
    if (built > 0) return;
    if (queued > 0) add(building, what);
    else add(missing, what);
  };
  piece(homes, queued_homes, "homes");
  piece(jobs, queued_jobs, "jobs");
  piece(service_capacity, queued_services, "services");
  if (missing.empty() && building.empty())
    return " hint=seeded-waiting-residents";
  std::string hint = " hint=";
  if (!missing.empty()) hint += "build-" + missing;
  if (!building.empty()) {
    if (!missing.empty()) hint += " ";
    hint += "building-" + building;
  }
  return hint;
}


// ADR 0026 slice 6a: one-tap seed bundle (pure core).
// Seeding an empty district by hand is seven palette
// taps; the bundle names exactly the pieces the seed
// hint still asks for, at the amounts slice 5c proved
// fill a district (500 homes / 300 jobs / 500 each of
// food, health, education, power, water -> 480
// residents in six months). Slice 6r adds 500 each of
// leisure/safety/transport/green: slice 6p proved a
// seeded district without them caps utility at 448
// (< 600 objective floor) however much of the built
// services it adds, so the one-tap seed must build
// all seven services. A piece already built or
// queued is skipped (never double-ordered); an
// inhabited district gets an all-zero bundle. Amounts
// are [GT] until playtest. The shell maps each nonzero
// field to its PlayerTool; this layer stays tool-free
// so sim.hpp can include it without a cycle.
struct SeedBundle {
  int64_t homes = 0;
  int64_t jobs = 0;
  int64_t food = 0;
  int64_t health = 0;
  int64_t education = 0;
  int64_t leisure = 0;
  int64_t safety = 0;
  int64_t transport = 0;
  int64_t green = 0;
  int64_t power = 0;
  int64_t water = 0;
  bool empty() const {
    return homes == 0 && jobs == 0 && food == 0 &&
           health == 0 && education == 0 && leisure == 0 &&
           safety == 0 && transport == 0 && green == 0 &&
           power == 0 && water == 0;
  }
};

inline SeedBundle district_seed_bundle(
    int64_t residents, int64_t homes, int64_t jobs,
    int64_t service_capacity, int64_t queued_homes = 0,
    int64_t queued_jobs = 0, int64_t queued_services = 0) {
  SeedBundle b;
  if (residents > kSeedMaxResidents) return b;
  if (homes <= 0 && queued_homes <= 0) b.homes = 500;
  if (jobs <= 0 && queued_jobs <= 0) b.jobs = 300;
  if (service_capacity <= 0 && queued_services <= 0) {
    b.food = b.health = b.education = b.leisure =
        b.safety = b.transport = b.green = b.power =
            b.water = 500;
  }
  return b;
}

}  // namespace astivale::sim
