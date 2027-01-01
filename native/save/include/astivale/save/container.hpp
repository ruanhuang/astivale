#pragma once
// Save container v1: bundles a sim snapshot + command log so a save
// can be both loaded directly and replay-verified. This is the blob
// that the SQLite save module will store per slot/chunk later; the
// container itself is storage-agnostic and platform-independent.
// "AVSV" | u16 version=1 | u16 reserved | u32 snapshot_len |
// u32 command_log_len | u64 command_log_hash | snapshot | log
// command_log_hash covers the raw log bytes, so any corruption of a
// command (even a still-decodable amount) fails closed.
// Decode validates both inner codecs (snapshot hash, command log)
// and that snapshot seed == command-log seed; fails closed.
#include <cstddef>
#include <cstdint>
#include <vector>
#include "astivale/sim/command_codec.hpp"
#include "astivale/sim/snapshot.hpp"

namespace astivale::save {

inline uint64_t command_log_hash(const uint8_t* data, size_t size) {
  uint64_t h = core::kHashSeed;
  for (size_t i = 0; i < size; ++i) h = core::hash_mix(h, data[i]);
  return h;
}

inline std::vector<uint8_t> encode_save(
    const sim::Snapshot& snapshot,
    const std::vector<sim::Command>& commands) {
  auto snap = sim::encode_snapshot(snapshot);
  if (snap.empty()) return {};
  auto log = sim::encode_command_log(snapshot.seed, commands);
  std::vector<uint8_t> out = {'A', 'V', 'S', 'V', 1, 0, 0, 0};
  auto put32 = [&](uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put32(static_cast<uint32_t>(snap.size()));
  put32(static_cast<uint32_t>(log.size()));
  uint64_t lh = command_log_hash(log.data(), log.size());
  for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(lh >> (8 * i)));
  out.insert(out.end(), snap.begin(), snap.end());
  out.insert(out.end(), log.begin(), log.end());
  return out;
}

inline bool decode_save(const uint8_t* data, size_t size,
                        sim::Snapshot* snapshot_out,
                        std::vector<sim::Command>* commands_out) {
  if (!data || !snapshot_out || !commands_out || size < 24) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'S' || data[3] != 'V')
    return false;
  if (data[4] != 1 || data[5] != 0 || data[6] != 0 || data[7] != 0)
    return false;
  auto get32 = [&](size_t off) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  uint32_t snap_len = get32(8);
  uint32_t log_len = get32(12);
  if (size != 24ull + snap_len + log_len) return false;
  uint64_t stored_hash = 0;
  for (int i = 7; i >= 0; --i) stored_hash = (stored_hash << 8) | data[16 + i];
  if (command_log_hash(data + 24 + snap_len, log_len) != stored_hash)
    return false;
  sim::Snapshot snapshot;
  if (!sim::decode_snapshot(data + 24, snap_len, &snapshot)) return false;
  uint64_t seed = 0;
  std::vector<sim::Command> commands;
  if (!sim::decode_command_log(data + 24 + snap_len, log_len, &seed,
                               &commands))
    return false;
  if (seed != snapshot.seed) return false;
  *snapshot_out = snapshot;
  *commands_out = std::move(commands);
  return true;
}

}  // namespace astivale::save
