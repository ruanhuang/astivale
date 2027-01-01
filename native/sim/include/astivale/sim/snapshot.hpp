#pragma once
// Deterministic sim snapshot codec v4 (docs/SNAPSHOT_V2.md):
// "AVSS" | u16 version=4 | u16 reserved | u64 seed | u64 tick |
// i64 population | i64 homes | i64 jobs | i64 food_capacity |
// i64 health_capacity | i64 education_capacity | u64 state_hash |
// AVCS cohort payload (80-byte header). Population is redundant
// (must equal the cohort total on decode, kept for cheap
// listing); state_hash covers seed/tick/homes/jobs/services/
// cohorts exactly as Sim::state_hash. Decode fails closed on
// any mismatch. v3 (56-byte header, no services), v2 (48-byte,
// no jobs) and v1 (48 bytes, no cohorts, old scalar hash) still
// decode with the missing fields 0 and re-hash under v4.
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
  uint64_t state_hash = 0;
  CohortTable cohorts;
};

inline Snapshot snapshot_of(const Sim& sim, uint64_t seed) {
  Snapshot s;
  s.seed = seed;
  s.tick = sim.tick_count();
  s.population = sim.population();
  s.homes = sim.homes();
  s.jobs = sim.jobs();
  s.services = sim.services();
  s.state_hash = sim.state_hash();
  s.cohorts = sim.cohorts();
  return s;
}

// Hash of a snapshot's fields, recomputed exactly as Sim::state_hash.
inline uint64_t snapshot_hash(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  h = core::hash_mix(h, static_cast<uint64_t>(s.jobs));
  h = core::hash_mix(h, static_cast<uint64_t>(s.services.food_capacity));
  h = core::hash_mix(h, static_cast<uint64_t>(s.services.health_capacity));
  h = core::hash_mix(
      h, static_cast<uint64_t>(s.services.education_capacity));
  h = core::hash_mix(h, s.cohorts.state_hash());
  return h;
}

// Pre-v4 hash (v3 snapshots): identical but without services.
inline uint64_t snapshot_hash_v3(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  h = core::hash_mix(h, static_cast<uint64_t>(s.jobs));
  h = core::hash_mix(h, s.cohorts.state_hash());
  return h;
}

// Pre-v3 hash (v2 snapshots): identical but without jobs.
inline uint64_t snapshot_hash_v2(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  h = core::hash_mix(h, s.cohorts.state_hash());
  return h;
}

inline std::vector<uint8_t> encode_snapshot(const Snapshot& s) {
  if (s.population < 0 || s.homes < 0 || s.jobs < 0 ||
      s.services.food_capacity < 0 ||
      s.services.health_capacity < 0 ||
      s.services.education_capacity < 0)
    return {};
  if (!s.cohorts.invariants_hold()) return {};
  if (s.cohorts.total_residents() != s.population) return {};
  if (snapshot_hash(s) != s.state_hash) return {};
  std::vector<uint8_t> payload = encode_cohort_snapshot(s.cohorts);
  if (payload.empty()) return {};
  std::vector<uint8_t> out = {'A', 'V', 'S', 'S', 4, 0, 0, 0};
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
  put64(s.state_hash);
  out.insert(out.end(), payload.begin(), payload.end());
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
  if (data[4] == 4) {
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
      s.services.food_capacity < 0 ||
      s.services.health_capacity < 0 ||
      s.services.education_capacity < 0)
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
    s.state_hash = snapshot_hash(s);
    *out = std::move(s);
    return true;
  }
  if (data[4] != 2 && data[4] != 3 && data[4] != 4) return false;
  const size_t header = data[4] == 4 ? 80 : (data[4] == 3 ? 56 : 48);
  CohortTable cohorts;
  if (!decode_cohort_snapshot(data + header, size - header, &cohorts))
    return false;
  s.cohorts = std::move(cohorts);
  if (s.cohorts.total_residents() != s.population) return false;
  if (data[4] == 2) {
    if (snapshot_hash_v2(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v4, jobs/services=0
  } else if (data[4] == 3) {
    if (snapshot_hash_v3(s) != s.state_hash) return false;
    s.state_hash = snapshot_hash(s);  // migrate to v4, services=0
  } else if (snapshot_hash(s) != s.state_hash) {
    return false;
  }
  *out = std::move(s);
  return true;
}

}  // namespace astivale::sim
