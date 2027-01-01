#pragma once
// Cohort table snapshot codec v2 (ADR 0005 slice 1):
// "AVCS" | u16 version=2 | u16 reserved | u32 count |
// u32 reserved | per cohort: i32 district, i32 age_band,
// i32 income_band, i64 residents, i64 employed, i64 income
// (36 bytes) | u64 table state_hash (bands included).
// v1 rows (28 bytes, no bands) still decode with the default
// bands (age 2, income 2) after verifying the pre-band hash;
// encode_cohort_snapshot_v1 exists only to build migration
// fixtures. Decode fails closed: exact size, bounded count,
// invariants (incl. band ranges) and hash all verified before
// the table is handed back.
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "astivale/sim/cohorts.hpp"

namespace astivale::sim {

inline constexpr uint32_t kMaxSnapshotCohorts = 4'000'000;
inline constexpr size_t kCohortSnapshotHeader = 16;
inline constexpr size_t kCohortSnapshotRow = 36;     // v2
inline constexpr size_t kCohortSnapshotRowV1 = 28;   // v1

namespace detail {
inline std::vector<uint8_t> encode_cohort_snapshot_impl(
    const CohortTable& table, bool with_bands) {
  if (!table.invariants_hold()) return {};
  if (table.size() > kMaxSnapshotCohorts) return {};
  std::vector<uint8_t> out = {'A', 'V', 'C', 'S',
                              static_cast<uint8_t>(with_bands ? 2 : 1),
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
    if (with_bands) {
      put32(static_cast<uint32_t>(table.age_band[i]));
      put32(static_cast<uint32_t>(table.income_band[i]));
    }
    put64(static_cast<uint64_t>(table.residents[i]));
    put64(static_cast<uint64_t>(table.employed[i]));
    put64(static_cast<uint64_t>(table.income[i]));
  }
  put64(with_bands ? table.state_hash()
                   : table.state_hash_pre_bands());
  return out;
}
}  // namespace detail

inline std::vector<uint8_t> encode_cohort_snapshot(
    const CohortTable& table) {
  return detail::encode_cohort_snapshot_impl(table, true);
}
// Migration fixtures only: byte-exact pre-band payload.
inline std::vector<uint8_t> encode_cohort_snapshot_v1(
    const CohortTable& table) {
  return detail::encode_cohort_snapshot_impl(table, false);
}

inline bool decode_cohort_snapshot(const uint8_t* data, size_t size,
                                   CohortTable* out) {
  if (!data || !out) return false;
  if (size < kCohortSnapshotHeader + 8) return false;
  if (data[0] != 'A' || data[1] != 'V' || data[2] != 'C' ||
      data[3] != 'S')
    return false;
  if ((data[4] != 1 && data[4] != 2) || data[5] != 0 ||
      data[6] != 0 || data[7] != 0)
    return false;
  const bool with_bands = data[4] == 2;
  const size_t row = with_bands ? kCohortSnapshotRow
                                : kCohortSnapshotRowV1;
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
                          static_cast<size_t>(count) * row + 8;
  if (size != expected) return false;
  CohortTable table;
  table.resize(count);  // default bands; v2 rows overwrite them
  size_t off = kCohortSnapshotHeader;
  for (uint32_t i = 0; i < count; ++i) {
    table.district[i] = static_cast<int32_t>(get32(off));
    size_t p = off + 4;
    if (with_bands) {
      table.age_band[i] = static_cast<int32_t>(get32(p));
      table.income_band[i] = static_cast<int32_t>(get32(p + 4));
      p += 8;
    }
    table.residents[i] = static_cast<int64_t>(get64(p));
    table.employed[i] = static_cast<int64_t>(get64(p + 8));
    table.income[i] = static_cast<int64_t>(get64(p + 16));
    off += row;
  }
  if (!table.invariants_hold()) return false;
  const uint64_t want = with_bands ? table.state_hash()
                                   : table.state_hash_pre_bands();
  if (want != get64(off)) return false;
  *out = std::move(table);
  return true;
}

}  // namespace astivale::sim
