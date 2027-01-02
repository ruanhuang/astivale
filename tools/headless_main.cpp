// Phase 1 headless host runner: deterministic scenario without any
// platform/render dependency. Same seed + ticks => same hash on every
// host; used by CI and future replay checks.
// Usage: astivale_headless [--seed=N] [--ticks=N] [--save=path]
//        astivale_headless --load=path [--ticks=N]  (restore + continue)
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include "astivale/core/log.hpp"
#include "astivale/save/container.hpp"
#include "astivale/sim/expansion.hpp"
#include "astivale/sim/sim.hpp"

int main(int argc, char** argv) {
  uint64_t seed = 42;
  uint64_t ticks = 100000;
  const char* save_path = nullptr;
  const char* load_path = nullptr;
  bool expand = false;  // ADR 0026 slice 4 balance probe
  for (int i = 1; i < argc; ++i) {
    auto parse = [&](const char* name, uint64_t* out) {
      size_t n = std::strlen(name);
      if (std::strncmp(argv[i], name, n) != 0 || argv[i][n] != '=') return false;
      char* end = nullptr;
      unsigned long long v = std::strtoull(argv[i] + n + 1, &end, 10);
      if (!end || *end) return false;
      *out = v;
      return true;
    };
    if (parse("--seed", &seed) || parse("--ticks", &ticks)) continue;
    if (std::strncmp(argv[i], "--save=", 7) == 0) { save_path = argv[i] + 7; continue; }
    if (std::strncmp(argv[i], "--load=", 7) == 0) { load_path = argv[i] + 7; continue; }
    if (std::strcmp(argv[i], "--expand") == 0) { expand = true; continue; }
    std::fprintf(stderr, "usage: %s [--seed=N] [--ticks=N]\n", argv[0]);
    return 2;
  }
  astivale::core::LogRing<> log;
  std::vector<astivale::sim::Command> commands = {
      {1, astivale::sim::CommandType::kBuildHomes, 1000},
      {1, astivale::sim::CommandType::kAddResidents, 500},
      {5000, astivale::sim::CommandType::kAddResidents, 2000},
      {1, astivale::sim::CommandType::kAddJobs, 1500},
      {1, astivale::sim::CommandType::kAddFoodCapacity, 3000},
      {1, astivale::sim::CommandType::kAddHealthCapacity, 3000},
      {1, astivale::sim::CommandType::kAddEducationCapacity, 3000},
      {1, astivale::sim::CommandType::kAddLeisureCapacity, 3000},
      {1, astivale::sim::CommandType::kAddSafetyCapacity, 3000},
      {1, astivale::sim::CommandType::kAddTransportCapacity, 3000},
      {1, astivale::sim::CommandType::kAddGreenCapacity, 3000}};
  astivale::sim::Sim sim(seed);
  if (load_path) {
    FILE* f = std::fopen(load_path, "rb");
    if (!f) { std::fprintf(stderr, "cannot open %s\n", load_path); return 1; }
    std::vector<uint8_t> bytes;
    uint8_t buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
      bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    astivale::sim::Snapshot snap;
    if (!astivale::save::decode_save(bytes.data(), bytes.size(), &snap,
                                     &commands)) {
      std::fprintf(stderr, "invalid save file %s\n", load_path);
      return 1;
    }
    seed = snap.seed;
    // District table restore (snapshot v6): scalar restore
    // would collapse every district into district 0.
    sim = astivale::sim::Sim::restore(
        snap.seed, snap.tick, std::move(snap.cohorts),
        std::move(snap.districts), snap.treasury,
        snap.income_tax_per_mille,
        snap.property_tax_milli_per_home,
        std::move(snap.construction), std::move(snap.zoning),
        std::move(snap.placement), std::move(snap.registry),
        std::move(snap.roads), snap.objectives_paid);
    // Re-enqueue only commands still in the future at snapshot time.
    for (const auto& c : commands)
      if (c.tick > snap.tick) sim.enqueue(c);
    log.push(astivale::core::LogLevel::kInfo, snap.tick, "headless",
             "save loaded");
  } else {
    for (const auto& c : commands) sim.enqueue(c);
  }
  log.push(astivale::core::LogLevel::kInfo, 0, "headless", "scenario start");
  for (uint64_t t = 0; t < ticks; ++t) {
    sim.tick();
    // Slice 4: scripted mayor founds a district the tick
    // it unlocks and is affordable, then seeds it like the
    // founding suburb; trajectory lines are the evidence.
    if (expand && sim.tick_count() % 3600 == 0) {
      const int64_t count = static_cast<int64_t>(
          sim.districts().district.size());
      const auto q = astivale::sim::expansion_quote(
          count, sim.population(), sim.treasury());
      std::printf("expand tick=%" PRIu64 " districts=%" PRId64
                  " pop=%" PRId64 " treasury=%" PRId64
                  " next=D%" PRId64 " need=%" PRId64
                  " cost=%" PRId64 " eligible=%d"
                  " affordable=%d last_reason=%" PRId64 "\n",
                  sim.tick_count(), count, sim.population(),
                  sim.treasury(), q.next_district,
                  q.population_needed, q.cost,
                  q.eligible ? 1 : 0, q.affordable ? 1 : 0,
                  sim.last_expansion().reason);
      if (q.eligible && q.affordable) {
        const uint64_t at = sim.tick_count() + 1;
        // Headless starts with district 0 only, so the
        // real next id is the row count (quote clamps its
        // pricing count to the founding pair).
        const int32_t d = static_cast<int32_t>(count);
        using CT = astivale::sim::CommandType;
        sim.enqueue({at, CT::kFoundDistrict, 0, d});
        sim.enqueue({at, CT::kBuildHomes, 800, d});
        sim.enqueue({at, CT::kAddJobs, 400, d});
        sim.enqueue({at, CT::kAddFoodCapacity, 1200, d});
        sim.enqueue({at, CT::kAddHealthCapacity, 1200, d});
        sim.enqueue({at, CT::kAddEducationCapacity, 1200, d});
        sim.enqueue({at, CT::kAddLeisureCapacity, 1200, d});
        sim.enqueue({at, CT::kAddSafetyCapacity, 1200, d});
        sim.enqueue({at, CT::kAddTransportCapacity, 1200, d});
        sim.enqueue({at, CT::kAddGreenCapacity, 1200, d});
        sim.enqueue({at, CT::kAddPowerCapacity, 1600, d});
        sim.enqueue({at, CT::kAddWaterCapacity, 1600, d});
      }
    }
  }
  log.push(astivale::core::LogLevel::kInfo, sim.tick_count(), "headless",
           "scenario done");
  for (size_t i = 0; i < log.size(); ++i) {
    const auto& e = log.at(i);
    std::printf("[%s] tick=%" PRIu64 " %s: %s\n",
                astivale::core::log_level_name(e.level), e.tick, e.tag,
                e.message);
  }
  std::printf("seed=%" PRIu64 " ticks=%" PRIu64 " pop=%" PRId64
              " homes=%" PRId64 " jobs=%" PRId64 " employed=%" PRId64
              " treasury=%" PRId64 " tax_pm=%" PRId64
              " prop_milli=%" PRId64 " queued=%" PRId64
              " abandoned=%" PRId64 "/%" PRId64
              " power=%" PRId64 " water=%" PRId64
              " objectives_paid=%" PRId64
              " hash=%016" PRIx64 "\n",
              seed, sim.tick_count(), sim.population(), sim.homes(),
              sim.jobs(), sim.employed(), sim.treasury(),
              sim.income_tax_per_mille(),
              sim.property_tax_milli_per_home(),
              sim.queued_units(), sim.last_abandonment().units,
              sim.last_abandonment().refund, sim.power_capacity(),
              sim.water_capacity(), sim.objectives_paid(),
              sim.state_hash());
  if (save_path) {
    auto bytes = astivale::save::encode_save(
        astivale::sim::snapshot_of(sim, seed), commands);
    FILE* f = std::fopen(save_path, "wb");
    if (!f || std::fwrite(bytes.data(), 1, bytes.size(), f) != bytes.size()) {
      std::fprintf(stderr, "cannot write %s\n", save_path);
      if (f) std::fclose(f);
      return 1;
    }
    std::fclose(f);
  }
  return (sim.population() >= 0 && sim.cohorts().invariants_hold() &&
          sim.districts().invariants_hold())
             ? 0
             : 1;
}
