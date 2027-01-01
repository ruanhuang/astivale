#pragma once
// Deterministic sim snapshot codec v1 (save-module foundation).
// "AVSS" | u16 version=1 | u16 reserved | u64 seed | u64 tick |
// i64 population | i64 homes | u64 state_hash   (48 bytes total)
// The embedded hash is verified on decode against a reconstructed
// state, so a corrupted snapshot fails closed instead of loading.
#include <cstddef>
#include <cstdint>
#include <vector>
#include "astivale/sim/sim.hpp"

namespace astivale::sim {

struct Snapshot {
  uint64_t seed = 0;
  uint64_t tick = 0;
  int64_t population = 0;
  int64_t homes = 0;
  uint64_t state_hash = 0;
};

inline Snapshot snapshot_of(const Sim& sim, uint64_t seed) {
  return {seed, sim.tick_count(), sim.population(), sim.homes(),
          sim.state_hash()};
}

inline std::vector<uint8_t> encode_snapshot(const Snapshot& s) {
  std::vector<uint8_t> out = {'A', 'V', 'S', 'S', 1, 0, 0, 0};
  auto put64 = [&](uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put64(s.seed);
  put64(s.tick);
  put64(static_cast<uint64_t>(s.population));
  put64(static_cast<uint64_t>(s.homes));
  put64(s.state_hash);
  return out;
}

// Hash of a snapshot's fields, recomputed exactly as Sim::state_hash.
inline uint64_t snapshot_hash(const Snapshot& s) {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, s.seed);
  h = core::hash_mix(h, s.tick);
  h = core::hash_mix(h, static_cast<uint64_t>(s.population));
  h = core::hash_mix(h, static_cast<uint64_t>(s.homes));
  return h;
}

inline bool decode_snapshot(const uint8_t* data, size_t size,
                            Snapshot* out) {
  if (!data || !out || size != 48) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'S' || data[3] != 'S')
    return false;
  if (data[4] != 1 || data[5] != 0 || data[6] != 0 || data[7] != 0)
    return false;
  auto get64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  Snapshot s{get64(8), get64(16), static_cast<int64_t>(get64(24)),
             static_cast<int64_t>(get64(32)), get64(40)};
  if (s.population < 0 || s.homes < 0) return false;
  if (snapshot_hash(s) != s.state_hash) return false;
  *out = s;
  return true;
}

}  // namespace astivale::sim
