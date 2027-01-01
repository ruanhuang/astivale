#pragma once
// Cohort table snapshot codec v1 (snapshot v2 design, step 1: the
// cohort payload that will join the Sim snapshot; wiring into Sim
// is a separate unit so the v1 snapshot hash stays stable until
// then). "AVCS" | u16 version=1 | u16 reserved | u32 count |
// u32 reserved | per cohort: i32 district, i64 residents,
// i64 employed, i64 income (28 bytes) | u64 table state_hash.
// Decode fails closed: exact size, bounded count, invariants and
// hash all verified before the table is handed back.
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "astivale/sim/cohorts.hpp"

namespace astivale::sim {

inline constexpr uint32_t kMaxSnapshotCohorts = 4'000'000;
inline constexpr size_t kCohortSnapshotHeader = 16;
inline constexpr size_t kCohortSnapshotRow = 28;

inline std::vector<uint8_t> encode_cohort_snapshot(
    const CohortTable& table) {
  if (!table.invariants_hold()) return {};
  if (table.size() > kMaxSnapshotCohorts) return {};
  std::vector<uint8_t> out = {'A', 'V', 'C', 'S', 1, 0, 0, 0};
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
    put64(static_cast<uint64_t>(table.residents[i]));
    put64(static_cast<uint64_t>(table.employed[i]));
    put64(static_cast<uint64_t>(table.income[i]));
  }
  put64(table.state_hash());
  return out;
}

inline bool decode_cohort_snapshot(const uint8_t* data, size_t size,
                                   CohortTable* out) {
  if (!data || !out) return false;
  if (size < kCohortSnapshotHeader + 8) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'C' ||
      data[3] != 'S')
    return false;
  if (data[4] != 1 || data[5] != 0 || data[6] != 0 || data[7] != 0)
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
  if (get32(12) != 0 || count > kMaxSnapshotCohorts) return false;
  const size_t expected = kCohortSnapshotHeader +
                          static_cast<size_t>(count) *
                              kCohortSnapshotRow +
                          8;
  if (size != expected) return false;
  CohortTable table;
  table.resize(count);
  size_t off = kCohortSnapshotHeader;
  for (uint32_t i = 0; i < count; ++i) {
    table.district[i] = static_cast<int32_t>(get32(off));
    table.residents[i] = static_cast<int64_t>(get64(off + 4));
    table.employed[i] = static_cast<int64_t>(get64(off + 12));
    table.income[i] = static_cast<int64_t>(get64(off + 20));
    off += kCohortSnapshotRow;
  }
  if (!table.invariants_hold()) return false;
  if (table.state_hash() != get64(off)) return false;
  *out = std::move(table);
  return true;
}

}  // namespace astivale::sim
