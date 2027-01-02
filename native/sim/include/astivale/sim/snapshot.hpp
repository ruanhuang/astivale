#pragma once
// Deterministic sim snapshot codec v20 (docs/SNAPSHOT_V2.md,
// ADR 0020 slice 5b): "AVSS" | u16 version=20 | u16 reserved | u64 seed |
// u64 tick | i64 population | i64 homes | i64 jobs | 7 x i64
// service capacity sums (food/health/education/leisure/safety/
// transport/green) | i64 treasury | i64 income_tax_per_mille |
// i64 property_tax_milli_per_home | u64 state_hash |
// AVCS cohort payload |
// AVDT v7 district payload | AVCQ v2 construction-queue
// payload (rows carry placement cell + auto_built) | AVZN
// v1 zoning payload | AVPL v1 placement payload | AVPB v1
// placed-building registry | AVRD v1 road cells |
// AVOB v1 objectives-paid mark (24 B)
// (136-byte header; header sums must equal district
// totals; queued units are not in the sums). Population is
// redundant (must equal the cohort total). state_hash covers
// seed/tick/district table (incl. condition)/cohorts/queue
// exactly as Sim::state_hash. Decode fails closed on any
// mismatch. v10 (same header, no AVCQ; migrates empty queue
// after verifying the v10 hash), v9 (128-byte header,
// no property-tax rate; migrates 1000 milli/home), v8 (AVDT v2, no
// condition; migrates condition=1000), v7 (112-byte header, no budget
// state; migrates treasury 0, tax 100 per mille), v6 (AVCS v1
// cohort payload without bands), v5 (80-byte header, AVDT v1
// rows without the four newer capacities), v4 (no district
// payload), v3/v2/v1 still decode with default bands and
// re-hash under v17; corrupt old hashes fail closed.
// v19 (AVRD, no AVOB; migrates objectives_paid = already
// achieved at load, no retroactive grant, after verifying
// the v19 hash), v18 (AVPB, no AVRD; migrates empty roads after
// verifying the v18 hash), v17 (AVCQ v2, AVPL, no AVPB;
// migrates empty registry
// after verifying the v17 hash), v16 (AVCQ v1, no AVPL; migrates empty placement grid
// after verifying the v16 hash), v15 (AVDT v6, no goods
// stock; migrates stock=0),
// v14 (AVDT v5, no transit; migrates transit=0),
// v13 (AVDT v4, no grid position; migrates spiral cells
// by row order), v12 (AVDT v3, no utilities; migrates
// power=water=homes+jobs), v11 (no AVZN; ceilings = built),
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>
#include "astivale/sim/cohort_snapshot.hpp"
#include "astivale/sim/sim.hpp"

namespace astivale::sim {

struct Snapshot {
  uint64_t seed = 0;
  uint64_t tick = 0;
  int64_t population = 0;
  int64_t homes = 0;
  int64_t jobs = 0;
  DistrictServices services;
  int64_t treasury = 0;
  int64_t income_tax_per_mille = 100;
  int64_t property_tax_milli_per_home = 1000;
  uint64_t state_hash = 0;
  CohortTable cohorts;
  DistrictTable districts;
  ConstructionQueue construction;
  ZoningTable zoning;
  PlacementGrid placement{0};
  std::vector<PlacedBuilding> registry;
  RoadGrid roads{0};
  int64_t objectives_paid = 0;  // ADR 0020 slice 5b
};

inline bool services_equal(const DistrictServices& a,
                           const DistrictServices& b) {
  return a.food_capacity == b.food_capacity &&
         a.health_capacity == b.health_capacity &&
         a.education_capacity == b.education_capacity &&
         a.leisure_capacity == b.leisure_capacity &&
         a.safety_capacity == b.safety_capacity &&
         a.transport_capacity == b.transport_capacity &&
         a.green_capacity == b.green_capacity;
}
inline bool services_nonneg(const DistrictServices& a) {
  return a.food_capacity >= 0 && a.health_capacity >= 0 &&
         a.education_capacity >= 0 && a.leisure_capacity >= 0 &&
         a.safety_capacity >= 0 && a.transport_capacity >= 0 &&
         a.green_capacity >= 0;
}

inline Snapshot snapshot_of(const Sim& sim, uint64_t seed) {
  Snapshot s;
  s.seed = seed;
  s.tick = sim.tick_count();
  s.population = sim.population();
  s.homes = sim.homes();
  s.jobs = sim.jobs();
  s.services = sim.services();
  s.treasury = sim.treasury();
  s.income_tax_per_mille = sim.income_tax_per_mille();
  s.property_tax_milli_per_home =
      sim.property_tax_milli_per_home();
  s.state_hash = sim.state_hash();
  s.cohorts = sim.cohorts();
  s.districts = sim.districts();
  s.construction = sim.construction_queue();
  s.zoning = sim.zoning();
  s.placement = sim.placement();
  s.registry = sim.placed_registry();
  s.roads = sim.roads();
  s.objectives_paid = sim.objectives_paid();
  return s;
}

// Snapshot-v18 hash: registry, pre-roads.
inline uint64_t snapshot_hash_v18(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash());
  h = core::hash_mix(h, s.zoning.state_hash());
  h = core::hash_mix(h, s.placement.hash());
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.placement.district_count()));
  h = core::hash_mix(
      h, placed_registry_hash_canonical(s.registry));
  return h;
}

// Snapshot-v19 hash: roads, pre-objectives-paid.
inline uint64_t snapshot_hash_v19(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash());
  h = core::hash_mix(h, s.zoning.state_hash());
  h = core::hash_mix(h, s.placement.hash());
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.placement.district_count()));
  h = core::hash_mix(
      h, placed_registry_hash_canonical(s.registry));
  h = core::hash_mix(h, s.roads.hash());
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.roads.district_count()));
  return h;
}

// Hash of a snapshot's fields, recomputed exactly as
// Sim::state_hash (v20: v19 hash + objectives-paid mark).
inline uint64_t snapshot_hash(const Snapshot& s) {
  return core::hash_mix(
      snapshot_hash_v19(s),
      static_cast<uint64_t>(s.objectives_paid));
}

// Migration baseline for pre-v20 saves (ADR 0020 slice 5b):
// objectives already achieved at load count as paid, so no
// retroactive grant. Same resident-weighted utility reading
// as Sim monthly payment and the shell objective line.
inline int64_t objectives_paid_baseline(const Snapshot& s) {
  __int128 weighted = 0;
  int64_t residents = 0;
  for (const DistrictSummary& d : district_summaries(
           s.cohorts, s.districts,
           deficit_austerity_milli(s.treasury),
           &s.construction)) {
    weighted += static_cast<__int128>(d.utility_milli) *
                d.residents;
    residents += d.residents;
  }
  const int64_t utility =
      residents > 0
          ? static_cast<int64_t>(weighted / residents)
          : 0;
  return evaluate_objectives(s.population, s.treasury, utility)
      .completed;
}

// AVOB v1 payload: magic | u8 version=1 | 3 reserved |
// i64 objectives_paid | u64 check hash. Exact 24 bytes.
inline constexpr size_t kObjectivesPayloadSize = 24;
inline uint64_t objectives_payload_check(int64_t paid) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, 0x41564f42ULL);  // "AVOB"
  h = core::hash_mix(h, static_cast<uint64_t>(paid));
  return h;
}
inline std::vector<uint8_t> encode_objectives_paid(
    int64_t paid) {
  if (paid < 0 || paid > kObjectiveCount) return {};
  std::vector<uint8_t> out = {'A', 'V', 'O', 'B', 1, 0, 0, 0};
  auto put64 = [&](uint64_t v) {
    for (int i = 0; i < 8; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put64(static_cast<uint64_t>(paid));
  put64(objectives_payload_check(paid));
  return out;
}
inline bool decode_objectives_paid(const uint8_t* data,
                                   size_t size,
                                   int64_t* out) {
  if (!data || !out || size != kObjectivesPayloadSize)
    return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'O' ||
      data[3] != 'B' || data[4] != 1 || data[5] != 0 ||
      data[6] != 0 || data[7] != 0)
    return false;
  auto get64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  const int64_t paid = static_cast<int64_t>(get64(8));
  if (paid < 0 || paid > kObjectiveCount) return false;
  if (get64(16) != objectives_payload_check(paid))
    return false;
  *out = paid;
  return true;
}

// Snapshot-v17 hash: placement grid, pre-auto queue, no
// registry.
inline uint64_t snapshot_hash_v17(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_v17());
  h = core::hash_mix(h, s.zoning.state_hash());
  h = core::hash_mix(h, s.placement.hash());
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.placement.district_count()));
  return h;
}

// Snapshot-v16 hash: goods districts, pre-cell queue, no
// placement grid.
inline uint64_t snapshot_hash_v16(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_pre_cell());
  h = core::hash_mix(h, s.zoning.state_hash());
  return h;
}

// Snapshot-v15 hash: transit, pre-goods districts.
inline uint64_t snapshot_hash_v15(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_goods());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_pre_cell());
  h = core::hash_mix(h, s.zoning.state_hash());
  return h;
}

// Snapshot-v14 hash: position, pre-transit districts.
inline uint64_t snapshot_hash_v14(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_transit());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_pre_cell());
  h = core::hash_mix(h, s.zoning.state_hash());
  return h;
}

// Snapshot-v13 hash: utilities, pre-position districts.
inline uint64_t snapshot_hash_v13(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_position());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_pre_cell());
  h = core::hash_mix(h, s.zoning.state_hash());
  return h;
}

// Snapshot-v12 hash: zoning, pre-utilities districts.
inline uint64_t snapshot_hash_v12(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_utilities());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_pre_cell());
  h = core::hash_mix(h, s.zoning.state_hash());
  return h;
}

// Snapshot-v11 hash: construction queue, no zoning ceilings.
inline uint64_t snapshot_hash_v11(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_utilities());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  h = core::hash_mix(h, s.construction.state_hash_pre_cell());
  return h;
}

// Snapshot-v10 hash: property rate, no construction queue.
inline uint64_t snapshot_hash_v10(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_utilities());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.property_tax_milli_per_home));
  return h;
}

// Snapshot-v9 hash: condition districts, no property rate.
inline uint64_t snapshot_hash_v9(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_utilities());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  return h;
}

// Snapshot-v8 hash: budget state, pre-condition districts.
inline uint64_t snapshot_hash_v8(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_condition());
  h = core::hash_mix(h, s.cohorts.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(s.treasury));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.income_tax_per_mille));
  return h;
}

// Snapshot-v7 hash: bands, but no budget state.
inline uint64_t snapshot_hash_v7(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_condition());
  h = core::hash_mix(h, s.cohorts.state_hash());
  return h;
}

// Snapshot-v6 hash: current district table, pre-band cohorts.
inline uint64_t snapshot_hash_v6(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_pre_condition());
  h = core::hash_mix(h, s.cohorts.state_hash_pre_bands());
  return h;
}

// Snapshot-v5 hash: district table without the four newer
// capacity columns, pre-band cohorts.
inline uint64_t snapshot_hash_v5(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, s.districts.state_hash_v5());
  h = core::hash_mix(h, s.cohorts.state_hash_pre_bands());
  return h;
}

// Pre-v5 hash (v4 snapshots): scalar homes/jobs/services.
inline uint64_t snapshot_hash_v4(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  h = core::hash_mix(h, static_cast<uint64_t>(s.jobs));
  h = core::hash_mix(h, static_cast<uint64_t>(s.services.food_capacity));
  h = core::hash_mix(h, static_cast<uint64_t>(s.services.health_capacity));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.services.education_capacity));
  h = core::hash_mix(h, s.cohorts.state_hash_pre_bands());
  return h;
}

// Pre-v4 hash (v3 snapshots): identical but without services.
inline uint64_t snapshot_hash_v3(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  h = core::hash_mix(h, static_cast<uint64_t>(s.jobs));
  h = core::hash_mix(h, s.cohorts.state_hash_pre_bands());
  return h;
}

// Pre-v3 hash (v2 snapshots): identical but without jobs.
inline uint64_t snapshot_hash_v2(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  h = core::hash_mix(h, s.cohorts.state_hash_pre_bands());
  return h;
}


// District table payload "AVDT" v3: header 16 (magic, version,
// u32 count, u32 reserved) | per row i32 district + 9 x i64
// (homes, jobs, 7 service capacities) + 7 x i64 condition
// (132 bytes) | u64 table hash. v2 rows (76 bytes) decode with
// condition=1000, v1 rows (44 bytes, 3 capacities) with the
// newer capacities 0. Exact size, bounded count, invariants +
// hash verified.
inline constexpr uint32_t kMaxSnapshotDistricts = 1'000'000;
inline std::vector<uint8_t> encode_district_snapshot_impl(
    const DistrictTable& table, int version) {
  if (!table.invariants_hold()) return {};
  if (table.size() > kMaxSnapshotDistricts) return {};
  std::vector<uint8_t> out = {'A', 'V', 'D', 'T',
                              static_cast<uint8_t>(version),
                              0, 0, 0};
  auto put32 = [&](uint32_t v) {
    for (int i = 0; i < 4; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  auto put64 = [&](uint64_t v) {
    for (int i = 0; i < 8; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put32(static_cast<uint32_t>(table.size()));
  put32(0);
  for (size_t i = 0; i < table.size(); ++i) {
    put32(static_cast<uint32_t>(table.district[i]));
    put64(static_cast<uint64_t>(table.homes[i]));
    put64(static_cast<uint64_t>(table.jobs[i]));
    put64(static_cast<uint64_t>(table.food_capacity[i]));
    put64(static_cast<uint64_t>(table.health_capacity[i]));
    put64(static_cast<uint64_t>(table.education_capacity[i]));
    put64(static_cast<uint64_t>(table.leisure_capacity[i]));
    put64(static_cast<uint64_t>(table.safety_capacity[i]));
    put64(static_cast<uint64_t>(table.transport_capacity[i]));
    put64(static_cast<uint64_t>(table.green_capacity[i]));
    if (version >= 3)
      for (int64_t c : table.condition[i].v)
        put64(static_cast<uint64_t>(c));
    if (version >= 4) {
      put64(static_cast<uint64_t>(table.power_capacity[i]));
      put64(static_cast<uint64_t>(table.water_capacity[i]));
    }
    if (version >= 5) {
      put32(static_cast<uint32_t>(table.grid_x[i]));
      put32(static_cast<uint32_t>(table.grid_y[i]));
    }
    if (version >= 6)
      put64(static_cast<uint64_t>(table.transit_capacity[i]));
    if (version >= 7)
      put64(static_cast<uint64_t>(table.goods_stock[i]));
  }
  put64(version >= 7 ? table.state_hash()
        : version >= 6 ? table.state_hash_pre_goods()
        : version >= 5 ? table.state_hash_pre_transit()
        : version >= 4 ? table.state_hash_pre_position()
        : version >= 3 ? table.state_hash_pre_utilities()
                       : table.state_hash_pre_condition());
  return out;
}
inline std::vector<uint8_t> encode_district_snapshot(
    const DistrictTable& table) {
  return encode_district_snapshot_impl(table, 7);
}
// Legacy AVDT v6 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_district_snapshot_v6(
    const DistrictTable& table) {
  return encode_district_snapshot_impl(table, 6);
}
// Legacy AVDT v5 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_district_snapshot_v5(
    const DistrictTable& table) {
  return encode_district_snapshot_impl(table, 5);
}
// Legacy AVDT v4 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_district_snapshot_v4(
    const DistrictTable& table) {
  return encode_district_snapshot_impl(table, 4);
}
// Legacy AVDT v3 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_district_snapshot_v3(
    const DistrictTable& table) {
  return encode_district_snapshot_impl(table, 3);
}
// Legacy AVDT v2 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_district_snapshot_v2(
    const DistrictTable& table) {
  return encode_district_snapshot_impl(table, 2);
}
inline bool decode_district_snapshot(const uint8_t* data, size_t size,
                                     DistrictTable* out) {
  if (!data || !out || size < 24) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'D' ||
      data[3] != 'T')
    return false;
  if ((data[4] < 1 || data[4] > 7) || data[5] != 0 ||
      data[6] != 0 || data[7] != 0)
    return false;
  const size_t row = data[4] == 7 ? 172 : (data[4] == 6 ? 164 : (data[4] == 5 ? 156 : (data[4] == 4 ? 148 : (data[4] == 3 ? 132 : (data[4] == 2 ? 76 : 44)))));
  auto get32 = [&](size_t off) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  auto get64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  const uint32_t count = get32(8);
  if (get32(12) != 0 || count > kMaxSnapshotDistricts) return false;
  if (size != 16 + static_cast<size_t>(count) * row + 8) return false;
  DistrictTable table;
  size_t off = 16;
  for (uint32_t i = 0; i < count; ++i) {
    table.append_row(static_cast<int32_t>(get32(off)));
    table.homes[i] = static_cast<int64_t>(get64(off + 4));
    table.jobs[i] = static_cast<int64_t>(get64(off + 12));
    table.food_capacity[i] = static_cast<int64_t>(get64(off + 20));
    table.health_capacity[i] = static_cast<int64_t>(get64(off + 28));
    table.education_capacity[i] =
        static_cast<int64_t>(get64(off + 36));
    if (row >= 76) {
      table.leisure_capacity[i] =
          static_cast<int64_t>(get64(off + 44));
      table.safety_capacity[i] =
          static_cast<int64_t>(get64(off + 52));
      table.transport_capacity[i] =
          static_cast<int64_t>(get64(off + 60));
      table.green_capacity[i] =
          static_cast<int64_t>(get64(off + 68));
    }
    if (row >= 132)
      for (int svc = 0; svc < 7; ++svc)
        table.condition[i].v[svc] = static_cast<int64_t>(
            get64(off + 76 + 8 * static_cast<size_t>(svc)));
    if (row >= 148) {
      table.power_capacity[i] =
          static_cast<int64_t>(get64(off + 132));
      table.water_capacity[i] =
          static_cast<int64_t>(get64(off + 140));
    } else {
      // Pre-v13 migration: utilities cover built demand.
      table.power_capacity[i] = table.homes[i] + table.jobs[i];
      table.water_capacity[i] = table.power_capacity[i];
    }
    if (row >= 156) {
      // Pre-v14 rows keep the spiral cell append_row gave.
      table.grid_x[i] = static_cast<int32_t>(get32(off + 148));
      table.grid_y[i] = static_cast<int32_t>(get32(off + 152));
    }
    if (row >= 164)
      table.transit_capacity[i] =
          static_cast<int64_t>(get64(off + 156));
    if (row == 172)
      table.goods_stock[i] =
          static_cast<int64_t>(get64(off + 164));
    off += row;
  }
  if (!table.invariants_hold()) return false;
  const uint64_t want =
      row == 172 ? table.state_hash()
      : row == 164 ? table.state_hash_pre_goods()
      : row == 156 ? table.state_hash_pre_transit()
      : row == 148 ? table.state_hash_pre_position()
      : row == 132 ? table.state_hash_pre_utilities()
      : row == 76 ? table.state_hash_pre_condition()
                  : table.state_hash_v5();
  if (want != get64(off)) return false;
  *out = std::move(table);
  return true;
}

// Construction queue payload "AVCQ" v2 (ADR 0021 slice
// 2b-ii): header 24 (magic, version, u32 count, u32
// reserved, u64 next_id) | per row 8 x i64/u64 (id,
// district, kind, units_total, units_done, milli_progress,
// cell_x, cell_z) | u64 queue hash. v1 rows omit the cell
// (decode as -1/-1, pre-cell hash). Exact size, bounded
// count, invariants + hash verified.
inline constexpr uint32_t kMaxSnapshotQueueRows = 1'000'000;
inline std::vector<uint8_t> encode_construction_snapshot_impl(
    const ConstructionQueue& queue, int version) {
  if (!queue.invariants_hold()) return {};
  if (queue.rows.size() > kMaxSnapshotQueueRows) return {};
  std::vector<uint8_t> out = {'A', 'V', 'C', 'Q',
                              static_cast<uint8_t>(version),
                              0, 0, 0};
  auto put32 = [&](uint32_t v) {
    for (int i = 0; i < 4; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  auto put64 = [&](uint64_t v) {
    for (int i = 0; i < 8; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put32(static_cast<uint32_t>(queue.rows.size()));
  put32(0);
  put64(queue.next_id);
  for (const ConstructionRow& r : queue.rows) {
    put64(r.id);
    put64(static_cast<uint64_t>(r.district));
    put64(static_cast<uint64_t>(r.kind));
    put64(static_cast<uint64_t>(r.units_total));
    put64(static_cast<uint64_t>(r.units_done));
    put64(static_cast<uint64_t>(r.milli_progress));
    if (version >= 2) {
      put64(static_cast<uint64_t>(r.cell_x));
      put64(static_cast<uint64_t>(r.cell_z));
    }
    if (version >= 3)
      put64(r.auto_built ? 1 : 0);
  }
  put64(version >= 3 ? queue.state_hash()
        : version >= 2 ? queue.state_hash_v17()
                       : queue.state_hash_pre_cell());
  return out;
}
inline std::vector<uint8_t> encode_construction_snapshot(
    const ConstructionQueue& queue) {
  return encode_construction_snapshot_impl(queue, 3);
}
// Legacy AVCQ v2 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_construction_snapshot_v2(
    const ConstructionQueue& queue) {
  return encode_construction_snapshot_impl(queue, 2);
}
// Legacy AVCQ v1 encoder, for migration fixtures only.
inline std::vector<uint8_t> encode_construction_snapshot_v1(
    const ConstructionQueue& queue) {
  return encode_construction_snapshot_impl(queue, 1);
}
inline bool decode_construction_snapshot(const uint8_t* data,
                                         size_t size,
                                         ConstructionQueue* out) {
  if (!data || !out || size < 32) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'C' ||
      data[3] != 'Q')
    return false;
  if ((data[4] < 1 || data[4] > 3) || data[5] != 0 ||
      data[6] != 0 || data[7] != 0)
    return false;
  const size_t row = data[4] == 3 ? 72 : (data[4] == 2 ? 64 : 48);
  auto get32 = [&](size_t off) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  auto get64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  const uint32_t count = get32(8);
  if (get32(12) != 0 || count > kMaxSnapshotQueueRows)
    return false;
  if (size != 24 + static_cast<size_t>(count) * row + 8)
    return false;
  ConstructionQueue queue;
  queue.next_id = get64(16);
  size_t off = 24;
  for (uint32_t i = 0; i < count; ++i) {
    ConstructionRow r;
    r.id = get64(off);
    r.district = static_cast<int64_t>(get64(off + 8));
    if (get64(off + 16) > 11) return false;
    r.kind = static_cast<int>(get64(off + 16));
    r.units_total = static_cast<int64_t>(get64(off + 24));
    r.units_done = static_cast<int64_t>(get64(off + 32));
    r.milli_progress = static_cast<int64_t>(get64(off + 40));
    if (row >= 64) {
      r.cell_x = static_cast<int64_t>(get64(off + 48));
      r.cell_z = static_cast<int64_t>(get64(off + 56));
    }
    if (row == 72) {
      const uint64_t flag = get64(off + 64);
      if (flag > 1) return false;
      r.auto_built = flag == 1;
    }
    queue.rows.push_back(r);
    off += row;
  }
  if (!queue.invariants_hold()) return false;
  const uint64_t want = row == 72
                            ? queue.state_hash()
                        : row == 64
                            ? queue.state_hash_v17()
                            : queue.state_hash_pre_cell();
  if (want != get64(off)) return false;
  *out = std::move(queue);
  return true;
}

// Zoning payload "AVZN" v1 (ADR 0009 slice 2): header 16
// (magic, version, u32 count, u32 reserved) | per row i32
// district + 3 x i64 ceilings (28 bytes) | u64 table hash.
// Exact size, bounded count, invariants + hash verified.
inline std::vector<uint8_t> encode_zoning_snapshot(
    const ZoningTable& table) {
  if (!table.invariants_hold()) return {};
  if (table.rows.size() > kMaxSnapshotDistricts) return {};
  std::vector<uint8_t> out = {'A', 'V', 'Z', 'N', 1, 0, 0, 0};
  auto put32 = [&](uint32_t v) {
    for (int i = 0; i < 4; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  auto put64 = [&](uint64_t v) {
    for (int i = 0; i < 8; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put32(static_cast<uint32_t>(table.rows.size()));
  put32(0);
  for (const ZoningRow& r : table.rows) {
    put32(static_cast<uint32_t>(r.district));
    for (int u = 0; u < kZoneUses; ++u)
      put64(static_cast<uint64_t>(r.ceilings[u]));
  }
  put64(table.state_hash());
  return out;
}
inline bool decode_zoning_snapshot(const uint8_t* data,
                                   size_t size,
                                   ZoningTable* out) {
  if (!data || !out || size < 24) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'Z' ||
      data[3] != 'N')
    return false;
  if (data[4] != 1 || data[5] != 0 || data[6] != 0 ||
      data[7] != 0)
    return false;
  auto get32 = [&](size_t off) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  auto get64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  const uint32_t count = get32(8);
  if (get32(12) != 0 || count > kMaxSnapshotDistricts)
    return false;
  if (size != 16 + static_cast<size_t>(count) * 28 + 8)
    return false;
  ZoningTable table;
  size_t off = 16;
  for (uint32_t i = 0; i < count; ++i) {
    ZoningRow r;
    r.district = static_cast<int32_t>(get32(off));
    for (int u = 0; u < kZoneUses; ++u)
      r.ceilings[u] = static_cast<int64_t>(
          get64(off + 4 + 8 * static_cast<size_t>(u)));
    table.rows.push_back(r);
    off += 28;
  }
  if (!table.invariants_hold()) return false;
  if (table.state_hash() != get64(off)) return false;
  *out = std::move(table);
  return true;
}
// Migration ceilings for pre-v12 snapshots: ceilings = built
// capacity per district (clamped), so existing cities do not
// shrink and gain no free development headroom.
inline ZoningTable zoning_migrated_from_built(
    const DistrictTable& districts) {
  ZoningTable table;
  auto clamp_cap = [](int64_t v) {
    return v < 0 ? int64_t{0}
           : (v > kMaxZonedUnits ? kMaxZonedUnits : v);
  };
  for (size_t i = 0; i < districts.size(); ++i) {
    const DistrictServices svc = districts.services_of(i);
    ZoningRow r;
    r.district = districts.district[i];
    r.ceilings = {clamp_cap(districts.homes[i]),
                  clamp_cap(districts.jobs[i]),
                  clamp_cap(svc.food_capacity +
                            svc.health_capacity +
                            svc.education_capacity +
                            svc.leisure_capacity +
                            svc.safety_capacity +
                            svc.transport_capacity +
                            svc.green_capacity)};
    table.rows.push_back(r);
  }
  return table;
}

// Placement/queue cross-check (ADR 0021 slices 2b-ii+5b):
// every placed queue row holds exactly its reserved
// footprint rect (size from kind), reserved cells are
// exactly the placed rects, grid within the AVPL cap.
// Occupied cells are free-standing history. A pre-5b save
// holding a placed service (1 reserved cell) now fails
// this check closed; no such save was ever sent to Nam
// (final-only), so no migration is owed.
inline bool placement_consistent(const Snapshot& s) {
  if (s.placement.district_count() < 0 ||
      s.placement.district_count() > kMaxPlacementDistricts)
    return false;
  int64_t placed_cells = 0;
  for (const ConstructionRow& r : s.construction.rows) {
    if (r.cell_x < 0) continue;
    const auto fp = footprint_for_kind(r.kind);
    if (!fp) return false;
    placed_cells += fp->cells();
    if (!s.placement.rect_reserved(r.district, r.cell_x,
                                   r.cell_z, fp->width,
                                   fp->depth))
      return false;
  }
  return placed_cells == s.placement.total_reserved();
}

inline std::vector<uint8_t> encode_snapshot(const Snapshot& s) {
  if (s.population < 0 || s.homes < 0 || s.jobs < 0 ||
      !services_nonneg(s.services))
    return {};
  if (s.treasury > kMaxBalance || s.treasury < -kMaxBalance ||
      s.income_tax_per_mille < 0 || s.income_tax_per_mille > 1000 ||
      s.property_tax_milli_per_home < 0 ||
      s.property_tax_milli_per_home > 10000)
    return {};
  if (!s.cohorts.invariants_hold()) return {};
  if (!s.districts.invariants_hold()) return {};
  if (!s.construction.invariants_hold()) return {};
  if (!s.zoning.invariants_hold()) return {};
  if (!placement_consistent(s)) return {};
  if (!registry_consistent(s.registry, s.placement))
    return {};
  if (!roads_consistent(s.roads, s.placement)) return {};
  if (s.objectives_paid < 0 ||
      s.objectives_paid > kObjectiveCount)
    return {};
  if (s.cohorts.total_residents() != s.population) return {};
  const DistrictServices sums = s.districts.total_services();
  if (s.districts.total_homes() != s.homes ||
      s.districts.total_jobs() != s.jobs ||
      !services_equal(sums, s.services))
    return {};
  if (snapshot_hash(s) != s.state_hash) return {};
  std::vector<uint8_t> payload = encode_cohort_snapshot(s.cohorts);
  std::vector<uint8_t> dpayload =
      encode_district_snapshot(s.districts);
  std::vector<uint8_t> qpayload =
      encode_construction_snapshot(s.construction);
  std::vector<uint8_t> zpayload = encode_zoning_snapshot(s.zoning);
  std::vector<uint8_t> ppayload = encode_placement(s.placement);
  std::vector<uint8_t> bpayload = encode_placed_registry(
      s.registry, s.placement.district_count());
  std::vector<uint8_t> rpayload = encode_roads(s.roads);
  std::vector<uint8_t> opayload =
      encode_objectives_paid(s.objectives_paid);
  if (payload.empty() || dpayload.empty() || qpayload.empty() ||
      zpayload.empty() || bpayload.empty() ||
      rpayload.empty() || opayload.empty() ||
      !decode_placement(ppayload.data(), ppayload.size()))
    return {};
  std::vector<uint8_t> out = {'A', 'V', 'S', 'S', 20, 0, 0, 0};
  auto put64 = [&](uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put64(s.seed);
  put64(s.tick);
  put64(static_cast<uint64_t>(s.population));
  put64(static_cast<uint64_t>(s.homes));
  put64(static_cast<uint64_t>(s.jobs));
  put64(static_cast<uint64_t>(s.services.food_capacity));
  put64(static_cast<uint64_t>(s.services.health_capacity));
  put64(static_cast<uint64_t>(s.services.education_capacity));
  put64(static_cast<uint64_t>(s.services.leisure_capacity));
  put64(static_cast<uint64_t>(s.services.safety_capacity));
  put64(static_cast<uint64_t>(s.services.transport_capacity));
  put64(static_cast<uint64_t>(s.services.green_capacity));
  put64(static_cast<uint64_t>(s.treasury));
  put64(static_cast<uint64_t>(s.income_tax_per_mille));
  put64(static_cast<uint64_t>(s.property_tax_milli_per_home));
  put64(s.state_hash);
  out.insert(out.end(), payload.begin(), payload.end());
  out.insert(out.end(), dpayload.begin(), dpayload.end());
  out.insert(out.end(), qpayload.begin(), qpayload.end());
  out.insert(out.end(), zpayload.begin(), zpayload.end());
  out.insert(out.end(), ppayload.begin(), ppayload.end());
  out.insert(out.end(), bpayload.begin(), bpayload.end());
  out.insert(out.end(), rpayload.begin(), rpayload.end());
  out.insert(out.end(), opayload.begin(), opayload.end());
  return out;
}

inline bool decode_snapshot(const uint8_t* data, size_t size,
                            Snapshot* out) {
  if (!data || !out || size < 48) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'S' || data[3] != 'S')
    return false;
  if (data[5] != 0 || data[6] != 0 || data[7] != 0) return false;
  auto get64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  Snapshot s;
  s.seed = get64(8);
  s.tick = get64(16);
  s.population = static_cast<int64_t>(get64(24));
  s.homes = static_cast<int64_t>(get64(32));
  if (data[4] >= 10 && data[4] <= 20) {
    if (size < 136) return false;
    s.jobs = static_cast<int64_t>(get64(40));
    s.services.food_capacity = static_cast<int64_t>(get64(48));
    s.services.health_capacity = static_cast<int64_t>(get64(56));
    s.services.education_capacity = static_cast<int64_t>(get64(64));
    s.services.leisure_capacity = static_cast<int64_t>(get64(72));
    s.services.safety_capacity = static_cast<int64_t>(get64(80));
    s.services.transport_capacity = static_cast<int64_t>(get64(88));
    s.services.green_capacity = static_cast<int64_t>(get64(96));
    s.treasury = static_cast<int64_t>(get64(104));
    s.income_tax_per_mille = static_cast<int64_t>(get64(112));
    s.property_tax_milli_per_home =
        static_cast<int64_t>(get64(120));
    s.state_hash = get64(128);
  } else if (data[4] == 8 || data[4] == 9) {
    if (size < 128) return false;
    s.jobs = static_cast<int64_t>(get64(40));
    s.services.food_capacity = static_cast<int64_t>(get64(48));
    s.services.health_capacity = static_cast<int64_t>(get64(56));
    s.services.education_capacity = static_cast<int64_t>(get64(64));
    s.services.leisure_capacity = static_cast<int64_t>(get64(72));
    s.services.safety_capacity = static_cast<int64_t>(get64(80));
    s.services.transport_capacity = static_cast<int64_t>(get64(88));
    s.services.green_capacity = static_cast<int64_t>(get64(96));
    s.treasury = static_cast<int64_t>(get64(104));
    s.income_tax_per_mille = static_cast<int64_t>(get64(112));
    s.state_hash = get64(120);
  } else if (data[4] == 6 || data[4] == 7) {
    if (size < 112) return false;
    s.jobs = static_cast<int64_t>(get64(40));
    s.services.food_capacity = static_cast<int64_t>(get64(48));
    s.services.health_capacity = static_cast<int64_t>(get64(56));
    s.services.education_capacity = static_cast<int64_t>(get64(64));
    s.services.leisure_capacity = static_cast<int64_t>(get64(72));
    s.services.safety_capacity = static_cast<int64_t>(get64(80));
    s.services.transport_capacity = static_cast<int64_t>(get64(88));
    s.services.green_capacity = static_cast<int64_t>(get64(96));
    s.state_hash = get64(104);
  } else if (data[4] == 4 || data[4] == 5) {
    if (size < 80) return false;
    s.jobs = static_cast<int64_t>(get64(40));
    s.services.food_capacity = static_cast<int64_t>(get64(48));
    s.services.health_capacity = static_cast<int64_t>(get64(56));
    s.services.education_capacity = static_cast<int64_t>(get64(64));
    s.state_hash = get64(72);
  } else if (data[4] == 3) {
    if (size < 56) return false;
    s.jobs = static_cast<int64_t>(get64(40));
    s.state_hash = get64(48);
  } else {
    s.jobs = 0;
    s.state_hash = get64(40);
  }
  if (s.population < 0 || s.homes < 0 || s.jobs < 0 ||
      !services_nonneg(s.services))
    return false;
  if (s.treasury > kMaxBalance || s.treasury < -kMaxBalance ||
      s.income_tax_per_mille < 0 || s.income_tax_per_mille > 1000 ||
      s.property_tax_milli_per_home < 0 ||
      s.property_tax_milli_per_home > 10000)
    return false;
  if (data[4] == 1) {
    // v1 migration: verify the old scalar hash, then synthesise the
    // founding cohort and re-hash under v2 rules.
    if (size != 48) return false;
    uint64_t h = core::kHashSeed;
    h = core::hash_mix(h, s.seed);
    h = core::hash_mix(h, s.tick);
    h = core::hash_mix(h, static_cast<uint64_t>(s.population));
    h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
    if (h != s.state_hash) return false;
    s.cohorts.resize(1);
    s.cohorts.residents[0] = s.population;
    s.cohorts.employed[0] = s.population * 3 / 5;
    s.districts.append_row(0);
    s.districts.homes[0] = s.homes;
    s.districts.power_capacity[0] = s.homes;
    s.districts.water_capacity[0] = s.homes;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.objectives_paid = objectives_paid_baseline(s);
    s.state_hash = snapshot_hash(s);
    *out = std::move(s);
    return true;
  }
  if (data[4] < 2 || data[4] > 20) return false;
  const size_t header = data[4] >= 10 ? 136
      : (data[4] >= 8 ? 128
      : (data[4] >= 6 ? 112
      : (data[4] >= 4 ? 80 : (data[4] == 3 ? 56 : 48))));
  CohortTable cohorts;
  if (data[4] >= 5) {
    // Cohort payload length from its own header, then the
    // district payload must consume the rest exactly.
    if (size < header + kCohortSnapshotHeader + 8) return false;
    const uint8_t* cp = data + header;
    if (cp[0] != 'A' || cp[1] != 'V' || cp[2] != 'C' || cp[3] != 'S')
      return false;
    uint32_t count = 0;
    for (int i = 3; i >= 0; --i) count = (count << 8) | cp[8 + i];
    if (count > kMaxSnapshotCohorts) return false;
    // Cohort payload version is pinned by snapshot version:
    // v7+ -> AVCS v2 (bands), v5/v6 -> AVCS v1 (pre-band).
    if (cp[4] != (data[4] >= 7 ? 2 : 1)) return false;
    const size_t row = cp[4] == 2 ? kCohortSnapshotRow
                                  : kCohortSnapshotRowV1;
    const size_t clen = kCohortSnapshotHeader +
                        static_cast<size_t>(count) * row + 8;
    if (size < header + clen) return false;
    if (!decode_cohort_snapshot(cp, clen, &cohorts)) return false;
    if (size < header + clen + 5 ||
        data[header + clen + 4] !=
            (data[4] >= 16 ? 7
             : (data[4] == 15 ? 6
             : (data[4] == 14 ? 5
             : (data[4] == 13 ? 4
             : (data[4] >= 9 ? 3 : (data[4] >= 6 ? 2 : 1)))))))
      return false;
    // District payload length from its own header; v11 then
    // carries the AVCQ queue payload, older versions must
    // end exactly at the district payload.
    const uint8_t* dp = data + header + clen;
    if (size < header + clen + 16) return false;
    uint32_t dcount = 0;
    for (int i = 3; i >= 0; --i) dcount = (dcount << 8) | dp[8 + i];
    if (dcount > kMaxSnapshotDistricts) return false;
    const size_t drow = dp[4] == 7 ? 172 : (dp[4] == 6 ? 164 : (dp[4] == 5 ? 156 : (dp[4] == 4 ? 148 : (dp[4] == 3 ? 132 : (dp[4] == 2 ? 76 : 44)))));
    const size_t dlen = 16 + static_cast<size_t>(dcount) * drow + 8;
    if (size < header + clen + dlen) return false;
    DistrictTable districts;
    if (!decode_district_snapshot(dp, dlen, &districts))
      return false;
    s.districts = std::move(districts);
    if (data[4] >= 11) {
      // AVCQ length from its own header; v12 then carries
      // the AVZN zoning payload consuming the rest exactly.
      const uint8_t* qp = data + header + clen + dlen;
      if (size < header + clen + dlen + 24) return false;
      // AVCQ version pinned by snapshot version.
      if (qp[4] != (data[4] >= 18 ? 3 : (data[4] == 17 ? 2 : 1)))
        return false;
      uint32_t qcount = 0;
      for (int i = 3; i >= 0; --i)
        qcount = (qcount << 8) | qp[8 + i];
      if (qcount > kMaxSnapshotQueueRows) return false;
      const size_t qrow = data[4] >= 18 ? 72 : (data[4] == 17 ? 64 : 48);
      const size_t qlen =
          24 + static_cast<size_t>(qcount) * qrow + 8;
      if (size < header + clen + dlen + qlen) return false;
      if (!decode_construction_snapshot(qp, qlen,
                                        &s.construction))
        return false;
      if (data[4] >= 17) {
        // AVZN length from its header, then AVPL exact rest.
        const uint8_t* zp = qp + qlen;
        const size_t rest = size - header - clen - dlen - qlen;
        if (rest < 16) return false;
        uint32_t zcount = 0;
        for (int i = 3; i >= 0; --i)
          zcount = (zcount << 8) | zp[8 + i];
        if (zcount > kMaxSnapshotDistricts) return false;
        const size_t zlen =
            16 + static_cast<size_t>(zcount) * 28 + 8;
        if (rest < zlen) return false;
        if (!decode_zoning_snapshot(zp, zlen, &s.zoning))
          return false;
        if (data[4] >= 18) {
          // AVPL length from its header, then AVPB exact
          // rest (registry, ADR 0022 slice 4b-ii).
          const uint8_t* pp = zp + zlen;
          const size_t prest = rest - zlen;
          if (prest < kPlacementPayloadHeader) return false;
          uint32_t pdistricts = 0;
          for (int i = 3; i >= 0; --i)
            pdistricts = (pdistricts << 8) | pp[8 + i];
          if (pdistricts >
              static_cast<uint32_t>(kMaxPlacementDistricts))
            return false;
          const size_t plen = kPlacementPayloadHeader +
              static_cast<size_t>(pdistricts) *
                  PlacementGrid::words_per_district() * 16;
          if (prest < plen) return false;
          auto grid = decode_placement(pp, plen);
          if (!grid) return false;
          s.placement = std::move(*grid);
          // AVPB length from its header; v19 then carries
          // AVRD exact rest, v18 ends at AVPB.
          const uint8_t* bp = pp + plen;
          const size_t brest = prest - plen;
          if (brest < kPlacedPayloadHeader) return false;
          uint32_t bcount = 0;
          for (int i = 3; i >= 0; --i)
            bcount = (bcount << 8) | bp[12 + i];
          if (bcount >
              static_cast<uint32_t>(kMaxPlacedBuildings))
            return false;
          const size_t blen = kPlacedPayloadHeader +
              static_cast<size_t>(bcount) *
                  kPlacedPayloadRow;
          if (brest < blen) return false;
          auto reg = decode_placed_registry(
              bp, blen, s.placement.district_count());
          if (!reg) return false;
          s.registry = std::move(*reg);
          if (!registry_consistent(s.registry, s.placement))
            return false;
          if (data[4] >= 19) {
            // v20: AVRD length from district count, then
            // AVOB exact rest; v19 ends at AVRD.
            const size_t rlen =
                data[4] >= 20
                    ? kRoadPayloadHeader +
                          static_cast<size_t>(
                              s.placement.district_count()) *
                              (kPlacementCellsPerDistrict /
                               64) *
                              8
                    : brest - blen;
            if (brest - blen < rlen) return false;
            auto roads = decode_roads(
                bp + blen, rlen,
                s.placement.district_count());
            if (!roads) return false;
            s.roads = std::move(*roads);
            if (!roads_consistent(s.roads, s.placement))
              return false;
            if (data[4] >= 20 &&
                !decode_objectives_paid(
                    bp + blen + rlen,
                    brest - blen - rlen,
                    &s.objectives_paid))
              return false;
          } else if (brest != blen) {
            return false;
          }
        } else {
          auto grid = decode_placement(zp + zlen, rest - zlen);
          if (!grid) return false;
          s.placement = std::move(*grid);
        }
        if (!placement_consistent(s)) return false;
      } else if (data[4] >= 12) {
        if (!decode_zoning_snapshot(
                qp + qlen, size - header - clen - dlen - qlen,
                &s.zoning))
          return false;
      } else if (size != header + clen + dlen + qlen) {
        return false;
      }
    } else if (size != header + clen + dlen) {
      return false;
    }
    const DistrictServices sums = s.districts.total_services();
    if (s.districts.total_homes() != s.homes ||
        s.districts.total_jobs() != s.jobs ||
        !services_equal(sums, s.services))
      return false;
  } else {
    if (!decode_cohort_snapshot(data + header, size - header,
                                &cohorts))
      return false;
  }
  s.cohorts = std::move(cohorts);
  if (s.cohorts.total_residents() != s.population) return false;
  if (data[4] < 19)
    s.roads = RoadGrid(s.placement.district_count());
  if (data[4] < 20 && data[4] >= 5)
    s.objectives_paid = objectives_paid_baseline(s);
  if (data[4] == 20) {
    if (snapshot_hash(s) != s.state_hash) return false;
  } else if (data[4] == 19) {
    if (snapshot_hash_v19(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 18) {
    if (snapshot_hash_v18(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 17) {
    if (snapshot_hash_v17(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 16) {
    if (snapshot_hash_v16(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 15) {
    if (snapshot_hash_v15(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 14) {
    if (snapshot_hash_v14(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 13) {
    if (snapshot_hash_v13(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 12) {
    if (snapshot_hash_v12(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 11) {
    if (snapshot_hash_v11(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 10) {
    if (snapshot_hash_v10(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 9) {
    if (snapshot_hash_v9(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 8) {
    if (snapshot_hash_v8(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 7) {
    if (snapshot_hash_v7(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 6) {
    if (snapshot_hash_v6(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else if (data[4] == 5) {
    if (snapshot_hash_v5(s) != s.state_hash) return false;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.state_hash = snapshot_hash(s);  // migrate to v20
  } else {
    // Pre-v5: verify the old scalar hash, synthesise the
    // founding district-0 row, re-hash under v11.
    const uint64_t old = data[4] == 2   ? snapshot_hash_v2(s)
                         : data[4] == 3 ? snapshot_hash_v3(s)
                                        : snapshot_hash_v4(s);
    if (old != s.state_hash) return false;
    s.districts.append_row(0);
    s.districts.homes[0] = s.homes;
    s.districts.jobs[0] = s.jobs;
    s.districts.food_capacity[0] = s.services.food_capacity;
    s.districts.health_capacity[0] = s.services.health_capacity;
    s.districts.education_capacity[0] =
        s.services.education_capacity;
    s.districts.power_capacity[0] = s.homes + s.jobs;
    s.districts.water_capacity[0] = s.homes + s.jobs;
    s.zoning = zoning_migrated_from_built(s.districts);
    s.objectives_paid = objectives_paid_baseline(s);
    s.state_hash = snapshot_hash(s);
  }
  *out = std::move(s);
  return true;
}

// ADR 0014 slice 1: load-or-found decision for the shell
// city. No saved generation (nullptr) -> founding city.
// A valid snapshot -> restored exactly, hash verified
// against the snapshot. Anything else (empty, truncated,
// corrupt, hash mismatch after restore) -> founding city
// with kFallbackCorrupt recorded, never a crash and never
// a half-restored city. Pure over the blob; store access
// stays in the shell (slice 2).
enum class CityLoadOutcome {
  kFoundedNoSave,
  kLoaded,
  kFallbackCorrupt,
};
struct CityLoadResult {
  CityLoadOutcome outcome = CityLoadOutcome::kFoundedNoSave;
  Sim sim;
  explicit CityLoadResult(Sim founding)
      : sim(std::move(founding)) {}
};
inline CityLoadResult load_or_found(
    const std::vector<uint8_t>* blob, Sim founding) {
  CityLoadResult out(std::move(founding));
  if (!blob) return out;
  Snapshot snap;
  if (blob->empty() ||
      !decode_snapshot(blob->data(), blob->size(), &snap)) {
    out.outcome = CityLoadOutcome::kFallbackCorrupt;
    return out;
  }
  Sim restored = Sim::restore(
      snap.seed, snap.tick, snap.cohorts, snap.districts,
      snap.treasury, snap.income_tax_per_mille,
      snap.property_tax_milli_per_home, snap.construction,
      snap.zoning, snap.placement, snap.registry, snap.roads,
      snap.objectives_paid);
  if (restored.state_hash() != snap.state_hash) {
    out.outcome = CityLoadOutcome::kFallbackCorrupt;
    return out;
  }
  out.outcome = CityLoadOutcome::kLoaded;
  out.sim = std::move(restored);
  return out;
}

}  // namespace astivale::sim
