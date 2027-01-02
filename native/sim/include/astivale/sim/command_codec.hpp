#pragma once
// Deterministic command-log codec (Phase 1 replay foundation).
// Wire format v2, little-endian, fixed width, no padding reliance:
//   magic "AVCL" | u16 version=2 | u16 reserved=0 | u64 seed |
//   u64 count | count * (u64 tick, u32 type, i32 district,
//   i64 amount)  [24 B each]. v1 logs (20 B records, no district)
//   still decode with district=0.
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
  out.reserve(24 + commands.size() * 24);
  out.insert(out.end(), {'A', 'V', 'C', 'L'});
  put_u16(out, 2);
  put_u16(out, 0);
  put_u64(out, seed);
  put_u64(out, commands.size());
  for (const Command& c : commands) {
    put_u64(out, c.tick);
    put_u32(out, static_cast<uint32_t>(c.type));
    put_u32(out, static_cast<uint32_t>(c.district));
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
  const uint16_t version = get_u16(4);
  if ((version != 1 && version != 2) || get_u16(6) != 0) return false;
  const size_t record = version == 2 ? 24 : 20;
  uint64_t count = get_u64(16);
  if (count > (SIZE_MAX - 24) / record) return false;
  if (size != 24 + static_cast<size_t>(count) * record) return false;
  std::vector<Command> decoded;
  decoded.reserve(static_cast<size_t>(count));
  for (uint64_t i = 0; i < count; ++i) {
    size_t off = 24 + static_cast<size_t>(i) * record;
    uint32_t type = get_u32(off + 8);
    if (type != static_cast<uint32_t>(CommandType::kAddResidents) &&
        type != static_cast<uint32_t>(CommandType::kBuildHomes) &&
        type != static_cast<uint32_t>(CommandType::kAddJobs) &&
        type != static_cast<uint32_t>(CommandType::kAddFoodCapacity) &&
        type != static_cast<uint32_t>(CommandType::kAddHealthCapacity) &&
        type != static_cast<uint32_t>(CommandType::kAddEducationCapacity) &&
        type != static_cast<uint32_t>(CommandType::kAddLeisureCapacity) &&
        type != static_cast<uint32_t>(CommandType::kAddSafetyCapacity) &&
        type != static_cast<uint32_t>(CommandType::kAddTransportCapacity) &&
        type != static_cast<uint32_t>(CommandType::kAddGreenCapacity) &&
        type != static_cast<uint32_t>(
                    CommandType::kSetIncomeTaxPerMille) &&
        !(type >= 12 && type <= 29))  // maint/tax/cancel/zone/util/transit/roads/expand
      return false;
    Command c;
    c.tick = get_u64(off);
    c.type = static_cast<CommandType>(type);
    if (version == 2) {
      c.district = static_cast<int32_t>(get_u32(off + 12));
      if (c.district < 0) return false;  // corrupt: fail closed
      c.amount = static_cast<int64_t>(get_u64(off + 16));
    } else {
      c.district = 0;
      c.amount = static_cast<int64_t>(get_u64(off + 12));
    }
    decoded.push_back(c);
  }
  *seed_out = get_u64(8);
  *commands_out = std::move(decoded);
  return true;
}

}  // namespace astivale::sim
