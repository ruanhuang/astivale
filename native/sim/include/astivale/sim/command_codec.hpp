#pragma once
// Deterministic command-log codec (Phase 1 replay foundation).
// Wire format v1, little-endian, fixed width, no padding reliance:
//   magic "AVCL" | u16 version=1 | u16 reserved=0 | u64 seed |
//   u64 count | count * (u64 tick, u32 type, i64 amount)  [20 B each]
// Decoding validates magic/version/exact length/type range and fails
// closed (returns false, output untouched on error).
#include <cstddef>
#include <cstdint>
#include <vector>
#include "astivale/sim/sim.hpp"

namespace astivale::sim {

inline void put_u16(std::vector<uint8_t>& out, uint16_t v) {
  out.push_back(static_cast<uint8_t>(v));
  out.push_back(static_cast<uint8_t>(v >> 8));
}
inline void put_u32(std::vector<uint8_t>& out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
inline void put_u64(std::vector<uint8_t>& out, uint64_t v) {
  for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

inline std::vector<uint8_t> encode_command_log(
    uint64_t seed, const std::vector<Command>& commands) {
  std::vector<uint8_t> out;
  out.reserve(24 + commands.size() * 20);
  out.insert(out.end(), {'A', 'V', 'C', 'L'});
  put_u16(out, 1);
  put_u16(out, 0);
  put_u64(out, seed);
  put_u64(out, commands.size());
  for (const Command& c : commands) {
    put_u64(out, c.tick);
    put_u32(out, static_cast<uint32_t>(c.type));
    put_u64(out, static_cast<uint64_t>(c.amount));
  }
  return out;
}

inline bool decode_command_log(const uint8_t* data, size_t size,
                               uint64_t* seed_out,
                               std::vector<Command>* commands_out) {
  if (!data || !seed_out || !commands_out || size < 24) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'C' || data[3] != 'L')
    return false;
  auto get_u16 = [&](size_t off) {
    return static_cast<uint16_t>(data[off] | (data[off + 1] << 8));
  };
  auto get_u32 = [&](size_t off) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  auto get_u64 = [&](size_t off) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
  };
  if (get_u16(4) != 1 || get_u16(6) != 0) return false;
  uint64_t count = get_u64(16);
  if (count > (SIZE_MAX - 24) / 20) return false;
  if (size != 24 + static_cast<size_t>(count) * 20) return false;
  std::vector<Command> decoded;
  decoded.reserve(static_cast<size_t>(count));
  for (uint64_t i = 0; i < count; ++i) {
    size_t off = 24 + static_cast<size_t>(i) * 20;
    uint32_t type = get_u32(off + 8);
    if (type != static_cast<uint32_t>(CommandType::kAddResidents) &&
        type != static_cast<uint32_t>(CommandType::kBuildHomes))
      return false;
    decoded.push_back({get_u64(off), static_cast<CommandType>(type),
                       static_cast<int64_t>(get_u64(off + 12))});
  }
  *seed_out = get_u64(8);
  *commands_out = std::move(decoded);
  return true;
}

}  // namespace astivale::sim
