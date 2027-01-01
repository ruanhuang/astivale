#pragma once
#include <cstdint>
#include <vector>
#include "astivale/core/fixed.hpp"

namespace astivale::sim {

// Construction queue (ADR 0008 slices 1-2; Sim state since
// slice 2): a funded build takes build_months(kind) months
// [GT] instead of appearing instantly, so pacing is readable.
// kind order matches budget.hpp: 0 homes, 1 jobs, 2..8
// services food..green, 9 power, 10 water (ADR 0010). Progress is milliunits: each month
// adds ceil(1000 / build_months), units_done is the floored
// share of units_total, and the final month completes the
// remainder -- so every row finishes in exactly
// build_months advances, even a 1-unit build, with exact
// integer accounting throughout.
// Rows keep insertion order and a stable id (cancel in
// slice 3). Hostile rows fail closed: advance mutates
// nothing and reports applied=false.
inline constexpr int64_t kBuildMonths[12] = {
    2,  // homes
    2,  // jobs
    2,  // food
    6,  // health (hospital)
    3,  // education
    3,  // leisure
    4,  // safety
    4,  // transport
    2,  // green
  4,  // power [GT]
  3,  // water [GT]
  5,  // transit [GT] (ADR 0016)
};
inline constexpr int64_t kMaxQueuedUnits = int64_t{4'000'000'000LL};

struct ConstructionRow {
  uint64_t id = 0;
  int64_t district = 0;
  int kind = 0;
  int64_t units_total = 0;
  int64_t units_done = 0;
  int64_t milli_progress = 0;  // 0..999 while queued
  // ADR 0021 slice 2b: placement cell marker, -1/-1 =
  // unplaced (district-wide build); else both 0..63.
  int64_t cell_x = -1;
  int64_t cell_z = -1;
  // ADR 0022 slice 4b-ii: true only for zoning auto-builder
  // rows, so completion can record registry ownership.
  bool auto_built = false;
};
struct ConstructionCompletion {
  uint64_t id = 0;
  int64_t district = 0;
  int kind = 0;
  int64_t units = 0;  // completed this month
  bool finished = false;
  int64_t cell_x = -1;
  int64_t cell_z = -1;
  bool auto_built = false;
};
struct ConstructionCancel {
  bool applied = false;
  int64_t district = 0;
  int kind = 0;
  int64_t units_done = 0;   // already landed, stays built
  int64_t units_unbuilt = 0;
  int64_t cell_x = -1;
  int64_t cell_z = -1;
};
struct ConstructionAdvance {
  std::vector<ConstructionCompletion> completions;
  int64_t units_completed = 0;
  bool applied = false;
};

struct ConstructionQueue {
  std::vector<ConstructionRow> rows;
  uint64_t next_id = 1;

  bool invariants_hold() const {
    if (next_id == 0) return false;
    uint64_t prev_id = 0;
    for (const auto& r : rows) {
      if (r.id == 0 || r.id <= prev_id || r.id >= next_id)
        return false;
      prev_id = r.id;
      if (r.district < 0 || r.district > 2147483647LL ||
          r.kind < 0 || r.kind > 11)
        return false;
      if (r.units_total <= 0 ||
          r.units_total > kMaxQueuedUnits)
        return false;
      if (r.units_done < 0 || r.units_done >= r.units_total)
        return false;
      if (r.milli_progress < 0 || r.milli_progress > 999)
        return false;
      const bool unplaced = r.cell_x == -1 && r.cell_z == -1;
      const bool placed = r.cell_x >= 0 && r.cell_x < 64 &&
                          r.cell_z >= 0 && r.cell_z < 64;
      if (!unplaced && !placed) return false;
      // units_done must be the floored progress share.
      if (r.units_done !=
          r.units_total * r.milli_progress / 1000)
        return false;
    }
    return true;
  }
  // Returns the new row id, or 0 when rejected (hostile
  // input or broken queue); rejection mutates nothing.
  uint64_t enqueue(int64_t district, int kind,
                   int64_t units, int64_t cell_x = -1,
                   int64_t cell_z = -1,
                   bool auto_built = false) {
    if (!invariants_hold()) return 0;
    if (district < 0 || kind < 0 || kind > 11 || units <= 0 ||
        units > kMaxQueuedUnits)
      return 0;
    const bool unplaced = cell_x == -1 && cell_z == -1;
    const bool placed = cell_x >= 0 && cell_x < 64 &&
                        cell_z >= 0 && cell_z < 64;
    if (!unplaced && !placed) return 0;
    ConstructionRow r;
    r.id = next_id++;
    r.district = district;
    r.kind = kind;
    r.units_total = units;
    r.cell_x = cell_x;
    r.cell_z = cell_z;
    r.auto_built = auto_built;
    rows.push_back(r);
    return r.id;
  }
  uint64_t state_hash() const { return hash_impl(2); }
  // Cell hash without auto_built (AVCQ v2 / snapshot v17).
  uint64_t state_hash_v17() const { return hash_impl(1); }
  // Pre-cell hash (AVCQ v1 / snapshot <= v16 verification).
  uint64_t state_hash_pre_cell() const {
    return hash_impl(0);
  }
  uint64_t hash_impl(int mode) const {
    uint64_t h = core::kHashSeed;
    h = core::hash_mix(h, next_id);
    for (const auto& r : rows) {
      h = core::hash_mix(h, r.id);
      h = core::hash_mix(h, static_cast<uint64_t>(r.district));
      h = core::hash_mix(h, static_cast<uint64_t>(r.kind));
      h = core::hash_mix(h, static_cast<uint64_t>(r.units_total));
      h = core::hash_mix(h, static_cast<uint64_t>(r.units_done));
      h = core::hash_mix(
          h, static_cast<uint64_t>(r.milli_progress));
      if (mode >= 1) {
        h = core::hash_mix(
            h, static_cast<uint64_t>(r.cell_x));
        h = core::hash_mix(
            h, static_cast<uint64_t>(r.cell_z));
      }
      if (mode >= 2)
        h = core::hash_mix(h, r.auto_built ? 1 : 0);
    }
    return h;
  }
  int64_t queued_units() const {
    __int128 total = 0;
    for (const auto& r : rows)
      total += r.units_total - r.units_done;
    return total > kMaxQueuedUnits * 1024
               ? kMaxQueuedUnits * 1024
               : static_cast<int64_t>(total);
  }
  // Milli progress of one row (0..999 while queued), -1 for
  // an unknown id.
  int64_t progress_milli(uint64_t id) const {
    for (const auto& r : rows)
      if (r.id == id)
        return r.milli_progress;
    return -1;
  }
  // Cancel one queued row (ADR 0008 slice 3): completed
  // units stay built, the unbuilt remainder is removed.
  // Unknown id / broken queue: applied=false, no mutation.
  ConstructionCancel cancel(uint64_t id) {
    ConstructionCancel out;
    if (!invariants_hold()) return out;
    for (size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].id != id) continue;
      out.applied = true;
      out.district = rows[i].district;
      out.kind = rows[i].kind;
      out.units_done = rows[i].units_done;
      out.units_unbuilt =
          rows[i].units_total - rows[i].units_done;
      out.cell_x = rows[i].cell_x;
      out.cell_z = rows[i].cell_z;
      rows.erase(rows.begin() + static_cast<long>(i));
      return out;
    }
    return out;
  }
  ConstructionAdvance advance_month() {
    ConstructionAdvance out;
    if (!invariants_hold()) return out;
    out.applied = true;
    std::vector<ConstructionRow> kept;
    kept.reserve(rows.size());
    for (auto r : rows) {
      const int64_t months = kBuildMonths[r.kind];
      r.milli_progress += (1000 + months - 1) / months;
      const bool finished = r.milli_progress >= 1000;
      const int64_t new_done =
          finished ? r.units_total
                   : r.units_total * r.milli_progress / 1000;
      const int64_t done_now = new_done - r.units_done;
      r.units_done = new_done;
      ConstructionCompletion c;
      c.id = r.id;
      c.district = r.district;
      c.kind = r.kind;
      c.units = done_now;
      c.finished = finished;
      c.cell_x = r.cell_x;
      c.cell_z = r.cell_z;
      c.auto_built = r.auto_built;
      out.completions.push_back(c);
      out.units_completed += done_now;
      if (!c.finished) kept.push_back(r);
    }
    rows = kept;
    return out;
  }
};

}  // namespace astivale::sim
