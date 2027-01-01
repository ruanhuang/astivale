#pragma once
// ADR 0021 slice 1: cell-level placement pure core. The sim
// stays aggregate; placement records where the player put
// things at 8 m cell granularity inside each 512 m district
// cell (64x64 cells per district), feeding district
// capacity/construction in slice 2. Occupancy is a bitmap;
// every operation fails closed on hostile input with no
// mutation. Deterministic, integer-only, never presentation.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <cstring>
#include <vector>

#include "astivale/sim/geography.hpp"

namespace astivale::sim {

inline constexpr int64_t kPlacementCellMetres = 8;
inline constexpr int64_t kPlacementCellsPerSide =
    static_cast<int64_t>(kDistrictCellMetres) /
    kPlacementCellMetres;  // 64
inline constexpr int64_t kPlacementCellsPerDistrict =
    kPlacementCellsPerSide * kPlacementCellsPerSide;  // 4096

struct PlacementCell {
  int64_t district = -1;
  int64_t local_x = 0;  // 0..63 within the district cell
  int64_t local_z = 0;
};

// Ground point -> placement cell, consistent with
// district_at_ground: same district id for the same point,
// local cell from the offset inside the 512 m district
// square. Fails closed on non-finite/out-of-range input.
inline std::optional<PlacementCell> placement_cell_at_ground(
    double ground_x, double ground_z, int64_t district_count) {
  const auto district =
      district_at_ground(ground_x, ground_z, district_count);
  if (!district) return std::nullopt;
  const double half = kDistrictCellMetres / 2.0;
  const double cx =
      std::floor((ground_x + half) / kDistrictCellMetres);
  const double cz =
      std::floor((ground_z + half) / kDistrictCellMetres);
  const double ox = ground_x - (cx * kDistrictCellMetres - half);
  const double oz = ground_z - (cz * kDistrictCellMetres - half);
  int64_t lx = static_cast<int64_t>(ox / kPlacementCellMetres);
  int64_t lz = static_cast<int64_t>(oz / kPlacementCellMetres);
  if (lx < 0) lx = 0;
  if (lz < 0) lz = 0;
  if (lx >= kPlacementCellsPerSide) lx = kPlacementCellsPerSide - 1;
  if (lz >= kPlacementCellsPerSide) lz = kPlacementCellsPerSide - 1;
  return PlacementCell{*district, lx, lz};
}

class PlacementGrid {
 public:
  // district_count <= 0 yields an empty grid that rejects
  // everything (fail closed, never UB).
  explicit PlacementGrid(int64_t district_count)
      : districts_(district_count > 0 ? district_count : 0),
        words_(static_cast<size_t>(districts_) *
                   kWordsPerDistrict,
               0),
        reserved_(words_.size(), 0) {}

  int64_t district_count() const { return districts_; }

  bool occupied(int64_t district, int64_t local_x,
                int64_t local_z) const {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    return (words_[*idx / 64] >> (*idx % 64)) & 1ULL;
  }

  // Place on a free cell; false (no mutation) when the cell
  // is occupied or out of range.
  bool place(int64_t district, int64_t local_x, int64_t local_z) {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    uint64_t& word = words_[*idx / 64];
    const uint64_t bit = 1ULL << (*idx % 64);
    if (word & bit) return false;
    if (reserved_[*idx / 64] & bit) return false;
    word |= bit;
    ++total_;
    return true;
  }

  // Free an occupied cell; false when already free/invalid.
  bool clear(int64_t district, int64_t local_x, int64_t local_z) {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    uint64_t& word = words_[*idx / 64];
    const uint64_t bit = 1ULL << (*idx % 64);
    if (!(word & bit)) return false;
    word &= ~bit;
    --total_;
    return true;
  }

  // Slice 2b reservation lifecycle: reserve at enqueue
  // (cell blocked for other placements), complete when
  // construction lands (reserved -> occupied), release on
  // cancel. Every step fails closed with no mutation.
  bool reserved(int64_t district, int64_t local_x,
                int64_t local_z) const {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    return (reserved_[*idx / 64] >> (*idx % 64)) & 1ULL;
  }
  bool reserve(int64_t district, int64_t local_x,
               int64_t local_z) {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    const uint64_t bit = 1ULL << (*idx % 64);
    if ((words_[*idx / 64] | reserved_[*idx / 64]) & bit)
      return false;
    reserved_[*idx / 64] |= bit;
    ++reserved_total_;
    return true;
  }
  bool complete(int64_t district, int64_t local_x,
                int64_t local_z) {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    const uint64_t bit = 1ULL << (*idx % 64);
    if (!(reserved_[*idx / 64] & bit)) return false;
    reserved_[*idx / 64] &= ~bit;
    --reserved_total_;
    words_[*idx / 64] |= bit;
    ++total_;
    return true;
  }
  bool release_reserved(int64_t district, int64_t local_x,
                        int64_t local_z) {
    const auto idx = index(district, local_x, local_z);
    if (!idx) return false;
    const uint64_t bit = 1ULL << (*idx % 64);
    if (!(reserved_[*idx / 64] & bit)) return false;
    reserved_[*idx / 64] &= ~bit;
    --reserved_total_;
    return true;
  }
  int64_t total_reserved() const { return reserved_total_; }
  const std::vector<uint64_t>& reserved_words() const {
    return reserved_;
  }

  int64_t occupied_count(int64_t district) const {
    if (district < 0 || district >= districts_) return 0;
    int64_t n = 0;
    const size_t base =
        static_cast<size_t>(district) * kWordsPerDistrict;
    for (size_t i = 0; i < kWordsPerDistrict; ++i)
      n += __builtin_popcountll(words_[base + i]);
    return n;
  }
  // ADR 0022 slice 3: per-district reserved-cell count
  // for the district info line (claimed cells visible).
  int64_t reserved_count(int64_t district) const {
    if (district < 0 || district >= districts_) return 0;
    int64_t n = 0;
    const size_t base =
        static_cast<size_t>(district) * kWordsPerDistrict;
    for (size_t i = 0; i < kWordsPerDistrict; ++i)
      n += __builtin_popcountll(reserved_[base + i]);
    return n;
  }

  // ADR 0021 slice 5a footprint rects: anchor cell is the
  // tapped cell, rect extends +x/+z. Every rect op is
  // atomic: validate all cells first, mutate only when the
  // whole rect qualifies; hostile size/edge overlap fails
  // closed with no mutation. Max footprint 8x8 [GT].
  bool can_reserve_rect(int64_t district, int64_t x, int64_t z,
                        int64_t w, int64_t d) const {
    if (!rect_in_range(district, x, z, w, d)) return false;
    for (int64_t dz = 0; dz < d; ++dz)
      for (int64_t dx = 0; dx < w; ++dx) {
        const auto idx = index(district, x + dx, z + dz);
        const uint64_t bit = 1ULL << (*idx % 64);
        if ((words_[*idx / 64] | reserved_[*idx / 64]) & bit)
          return false;
      }
    return true;
  }
  bool reserve_rect(int64_t district, int64_t x, int64_t z,
                    int64_t w, int64_t d) {
    if (!can_reserve_rect(district, x, z, w, d)) return false;
    for (int64_t dz = 0; dz < d; ++dz)
      for (int64_t dx = 0; dx < w; ++dx) {
        const auto idx = index(district, x + dx, z + dz);
        reserved_[*idx / 64] |= 1ULL << (*idx % 64);
      }
    reserved_total_ += w * d;
    return true;
  }
  // Complete/release/clear require EVERY cell in the rect
  // to be in the source state (a partial rect is corrupt
  // or a wrong anchor: fail closed, no mutation).
  bool complete_rect(int64_t district, int64_t x, int64_t z,
                     int64_t w, int64_t d) {
    if (!rect_all(district, x, z, w, d, true)) return false;
    for (int64_t dz = 0; dz < d; ++dz)
      for (int64_t dx = 0; dx < w; ++dx) {
        const auto idx = index(district, x + dx, z + dz);
        const uint64_t bit = 1ULL << (*idx % 64);
        reserved_[*idx / 64] &= ~bit;
        words_[*idx / 64] |= bit;
      }
    reserved_total_ -= w * d;
    total_ += w * d;
    return true;
  }
  bool release_rect(int64_t district, int64_t x, int64_t z,
                    int64_t w, int64_t d) {
    if (!rect_all(district, x, z, w, d, true)) return false;
    for (int64_t dz = 0; dz < d; ++dz)
      for (int64_t dx = 0; dx < w; ++dx) {
        const auto idx = index(district, x + dx, z + dz);
        reserved_[*idx / 64] &= ~(1ULL << (*idx % 64));
      }
    reserved_total_ -= w * d;
    return true;
  }
  bool rect_reserved(int64_t district, int64_t x, int64_t z,
                     int64_t w, int64_t d) const {
    return rect_all(district, x, z, w, d, true);
  }
  bool rect_occupied(int64_t district, int64_t x, int64_t z,
                     int64_t w, int64_t d) const {
    return rect_all(district, x, z, w, d, false);
  }
  bool clear_rect(int64_t district, int64_t x, int64_t z,
                  int64_t w, int64_t d) {
    if (!rect_all(district, x, z, w, d, false)) return false;
    for (int64_t dz = 0; dz < d; ++dz)
      for (int64_t dx = 0; dx < w; ++dx) {
        const auto idx = index(district, x + dx, z + dz);
        words_[*idx / 64] &= ~(1ULL << (*idx % 64));
      }
    total_ -= w * d;
    return true;
  }

  int64_t total_occupied() const { return total_; }

  // FNV-1a over occupancy, for determinism checks once the
  // grid enters sim state (slice 2).
  uint64_t hash() const {
    uint64_t h = 1469598103934665603ull;
    for (uint64_t w : words_) {
      h ^= w;
      h *= 1099511628211ull;
    }
    for (uint64_t w : reserved_) {
      h ^= w + 0x9e3779b97f4a7c15ull;
      h *= 1099511628211ull;
    }
    return h;
  }

  const std::vector<uint64_t>& words() const { return words_; }
  static constexpr size_t words_per_district() {
    return kWordsPerDistrict;
  }
  // Restore from decoded words (slice 2a codec): size must
  // match district_count exactly or empty grid (fail closed).
  static PlacementGrid from_words(
      int64_t district_count, std::vector<uint64_t> words,
      std::vector<uint64_t> reserved = {}) {
    PlacementGrid g(district_count);
    if (district_count <= 0 ||
        words.size() != g.words_.size() ||
        (!reserved.empty() &&
         reserved.size() != g.reserved_.size()))
      return PlacementGrid(0);
    g.words_ = std::move(words);
    if (!reserved.empty()) g.reserved_ = std::move(reserved);
    // Occupied and reserved must be disjoint (fail closed).
    for (size_t i = 0; i < g.words_.size(); ++i)
      if (g.words_[i] & g.reserved_[i])
        return PlacementGrid(0);
    g.total_ = 0;
    for (uint64_t w : g.words_)
      g.total_ += __builtin_popcountll(w);
    g.reserved_total_ = 0;
    for (uint64_t w : g.reserved_)
      g.reserved_total_ += __builtin_popcountll(w);
    return g;
  }

 private:
  static constexpr size_t kWordsPerDistrict =
      static_cast<size_t>(kPlacementCellsPerDistrict / 64);  // 64
  bool rect_in_range(int64_t district, int64_t x, int64_t z,
                     int64_t w, int64_t d) const {
    return district >= 0 && district < districts_ && w >= 1 &&
           d >= 1 && w <= 8 && d <= 8 && x >= 0 && z >= 0 &&
           x + w <= kPlacementCellsPerSide &&
           z + d <= kPlacementCellsPerSide;
  }
  // reserved_state=true: all cells reserved, none occupied.
  // false: all cells occupied, none reserved.
  bool rect_all(int64_t district, int64_t x, int64_t z,
                int64_t w, int64_t d,
                bool reserved_state) const {
    if (!rect_in_range(district, x, z, w, d)) return false;
    for (int64_t dz = 0; dz < d; ++dz)
      for (int64_t dx = 0; dx < w; ++dx) {
        const auto idx = index(district, x + dx, z + dz);
        const uint64_t bit = 1ULL << (*idx % 64);
        const bool occ = words_[*idx / 64] & bit;
        const bool res = reserved_[*idx / 64] & bit;
        if (reserved_state ? !(res && !occ) : !(occ && !res))
          return false;
      }
    return true;
  }
  std::optional<size_t> index(int64_t district, int64_t local_x,
                              int64_t local_z) const {
    if (district < 0 || district >= districts_ || local_x < 0 ||
        local_z < 0 || local_x >= kPlacementCellsPerSide ||
        local_z >= kPlacementCellsPerSide)
      return std::nullopt;
    return static_cast<size_t>(
        district * kPlacementCellsPerDistrict +
        local_z * kPlacementCellsPerSide + local_x);
  }
  int64_t districts_ = 0;
  std::vector<uint64_t> words_;
  std::vector<uint64_t> reserved_;
  int64_t total_ = 0;
  int64_t reserved_total_ = 0;
};

// ADR 0021 slice 5a footprint per player tool id
// (player_tools.hpp PlayerTool 1..14; kept as ids here to
// avoid an include cycle). Homes/jobs 1x1, services and
// utilities 2x2 [GT]; demolish mirrors its build tool.
// Unknown/non-placement tool -> nullopt (fail closed).
// Slice 5b wires these rects into Sim reserve/complete/
// cancel/demolish; anchor cell persisted, size derived.
struct Footprint {
  int64_t width = 1;
  int64_t depth = 1;
  int64_t cells() const { return width * depth; }
};
inline std::optional<Footprint> footprint_for_tool_id(
    uint32_t tool_id) {
  switch (tool_id) {
    case 1: case 2: case 13: case 14:  // homes/jobs + demolish
      return Footprint{1, 1};
    case 3: case 4: case 5: case 6: case 7: case 8:
    case 9: case 10: case 11: case 12:  // services/utilities
      return Footprint{2, 2};
    default:
      return std::nullopt;
  }
}

// Placement preview validity for a player tool at a cell
// (shell ghost/toast before tap commits): true only when
// the tool has a footprint and its whole rect is free.
// Pure query, never mutates; unknown tool fails closed.
inline bool can_place_tool(const PlacementGrid& grid,
                           int64_t district, int64_t cell_x,
                           int64_t cell_z, uint32_t tool_id) {
  const auto fp = footprint_for_tool_id(tool_id);
  if (!fp) return false;
  return grid.can_reserve_rect(district, cell_x, cell_z,
                               fp->width, fp->depth);
}

// Construction kind (construction.hpp: 0 homes, 1 jobs,
// 2..8 services, 9..11 utilities) -> footprint. Slice 5b
// derives the rect from the persisted kind at reserve/
// complete/cancel/demolish, so no save-format change.
inline std::optional<Footprint> footprint_for_kind(int kind) {
  if (kind == 0 || kind == 1) return Footprint{1, 1};
  if (kind >= 2 && kind <= 11) return Footprint{2, 2};
  return std::nullopt;
}

// ADR 0022 slice 1: deterministic cell allocator for the
// zoning auto-builder. Among all free footprint anchors in
// a district, pick the one with the smallest splitmix64
// hash of (seed, district, x, z): seeded scatter, stable
// on every device, no RNG state, never mutates. Successive
// claims with the same seed take the next-smallest free
// anchor once earlier ones are reserved. Nullopt when no
// rect fits (full district / hostile size): caller falls
// back to district-wide development.
inline std::optional<PlacementCell> find_free_anchor(
    const PlacementGrid& grid, int64_t district, int64_t w,
    int64_t d, uint64_t seed) {
  if (w < 1 || d < 1 || w > 8 || d > 8 || district < 0 ||
      district >= grid.district_count())
    return std::nullopt;
  auto mix = [](uint64_t v) {
    v += 0x9e3779b97f4a7c15ull;
    v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ull;
    v = (v ^ (v >> 27)) * 0x94d049bb133111ebull;
    return v ^ (v >> 31);
  };
  std::optional<PlacementCell> best;
  uint64_t best_hash = ~uint64_t{0};
  for (int64_t z = 0; z + d <= kPlacementCellsPerSide; ++z)
    for (int64_t x = 0; x + w <= kPlacementCellsPerSide; ++x) {
      if (!grid.can_reserve_rect(district, x, z, w, d))
        continue;
      const uint64_t h = mix(
          seed ^ mix(static_cast<uint64_t>(district) *
                         0x100000001b3ull +
                     static_cast<uint64_t>(z) * 64 +
                     static_cast<uint64_t>(x)));
      if (!best || h < best_hash) {
        best = PlacementCell{district, x, z};
        best_hash = h;
      }
    }
  return best;
}

// ADR 0022 slice 4a: placed-building registry core.
// Occupancy bits alone cannot say WHICH occupied rects a
// dezone abandonment may free: kind, owner (player vs
// zoning auto-builder) and completion order are not in
// the grid, and freeing blindly could erase a building
// the player placed by hand. The registry records one
// entry per completed placed row (one unit, slice 2);
// slice 4b persists it (snapshot v18) and wires Sim
// completion/demolish/abandonment to it. Pure core here:
// validation + newest-first abandonment selection.
// Player-placed entries are NEVER selected: abandonment
// only reclaims what zoning auto-built [GT].
struct PlacedBuilding {
  int64_t district = -1;
  int64_t kind = -1;  // construction kind 0..11
  int64_t cell_x = -1;
  int64_t cell_z = -1;
  int64_t completed_tick = -1;
  bool auto_built = false;
};

// Zoning use of a construction kind: 0 homes, 1 jobs,
// 2 civic (services 2..8); utilities 9..11 are not zoned
// uses (-1), unknown kinds fail closed (-1).
inline int64_t zoning_use_of_kind(int64_t kind) {
  if (kind == 0 || kind == 1) return kind;
  if (kind >= 2 && kind <= 8) return 2;
  return -1;
}

inline bool placed_building_valid(const PlacedBuilding& b,
                                  int64_t district_count) {
  const auto fp = footprint_for_kind(
      static_cast<int>(b.kind));
  return fp && b.district >= 0 &&
         b.district < district_count && b.cell_x >= 0 &&
         b.cell_z >= 0 &&
         b.cell_x + fp->width <= kPlacementCellsPerSide &&
         b.cell_z + fp->depth <= kPlacementCellsPerSide &&
         b.completed_tick >= 0;
}

// Indices of registry entries to abandon: auto-built only,
// same district and zoning use, newest first
// (completed_tick desc; ties break by cell_z, cell_x,
// kind desc so selection is device-independent), at most
// `units` entries (one unit per placed row). Hostile
// use/units/district -> empty, never a partial guess.
inline std::vector<size_t> select_abandonment_impl(
    const std::vector<PlacedBuilding>& registry,
    int64_t district, int64_t use, int64_t kind,
    int64_t units) {
  std::vector<size_t> out;
  if (district < 0 || units <= 0) return out;
  if (kind < 0 && (use < 0 || use > 2)) return out;
  if (kind > 11) return out;
  for (size_t i = 0; i < registry.size(); ++i) {
    const PlacedBuilding& b = registry[i];
    const bool match =
        kind >= 0 ? b.kind == kind
                  : zoning_use_of_kind(b.kind) == use;
    if (b.auto_built && b.district == district && match &&
        placed_building_valid(b, district + 1))
      out.push_back(i);
  }
  std::sort(out.begin(), out.end(), [&](size_t a, size_t c) {
    const PlacedBuilding& x = registry[a];
    const PlacedBuilding& y = registry[c];
    if (x.completed_tick != y.completed_tick)
      return x.completed_tick > y.completed_tick;
    if (x.cell_z != y.cell_z) return x.cell_z > y.cell_z;
    if (x.cell_x != y.cell_x) return x.cell_x > y.cell_x;
    return x.kind > y.kind;
  });
  if (static_cast<int64_t>(out.size()) > units)
    out.resize(static_cast<size_t>(units));
  return out;
}

inline std::vector<size_t> select_abandonment(
    const std::vector<PlacedBuilding>& registry,
    int64_t district, int64_t use, int64_t units) {
  return select_abandonment_impl(registry, district, use,
                                 -1, units);
}
// Kind-exact variant (slice 4c civic removal splits by
// service, so freed rects must match the removed kind).
inline std::vector<size_t> select_abandonment_kind(
    const std::vector<PlacedBuilding>& registry,
    int64_t district, int64_t kind, int64_t units) {
  return select_abandonment_impl(registry, district, -1,
                                 kind, units);
}

inline constexpr int64_t kMaxPlacedBuildings = 262144;

// ADR 0022 slice 4b-i cross-check (snapshot v18 decode
// will call this): every registry entry's footprint rect
// is fully occupied in the grid, and no two entries
// overlap. Occupied cells without an entry are allowed
// (pre-registry saves migrate empty; demolish still
// works by rect). Fails closed on invalid entries.
inline bool registry_consistent(
    const std::vector<PlacedBuilding>& registry,
    const PlacementGrid& grid) {
  if (static_cast<int64_t>(registry.size()) >
      kMaxPlacedBuildings)
    return false;
  std::vector<uint64_t> claimed;
  claimed.reserve(registry.size() * 4);
  for (const PlacedBuilding& b : registry) {
    if (!placed_building_valid(b, grid.district_count()))
      return false;
    const auto fp = footprint_for_kind(
        static_cast<int>(b.kind));
    if (!grid.rect_occupied(b.district, b.cell_x, b.cell_z,
                            fp->width, fp->depth))
      return false;
    for (int64_t dz = 0; dz < fp->depth; ++dz)
      for (int64_t dx = 0; dx < fp->width; ++dx)
        claimed.push_back(
            (static_cast<uint64_t>(b.district) << 12) |
            static_cast<uint64_t>(
                (b.cell_z + dz) * kPlacementCellsPerSide +
                b.cell_x + dx));
  }
  std::sort(claimed.begin(), claimed.end());
  for (size_t i = 1; i < claimed.size(); ++i)
    if (claimed[i] == claimed[i - 1]) return false;
  return true;
}

inline constexpr int64_t kMaxPlacementDistricts = 4096;

// ADR 0022 slice 4b-i: registry payload codec "AVPB" v1
// (snapshot v18 will embed it beside AVPL; v17 saves have
// no registry and migrate to empty). Canonical order
// (district, cell_z, cell_x) strictly increasing, so
// bytes are deterministic and duplicate anchors are
// impossible; decode fails closed on any mismatch:
// exact length, caps, hash, per-entry validity, order.
// Header 24: magic | u16 ver=1 | u16 reserved=0 |
// u32 district_count | u32 count | u64 hash. Row 32:
// i32 district | i32 kind | i32 cell_x | i32 cell_z |
// i64 completed_tick | u8 auto_built | 7 zero pad.
inline constexpr size_t kPlacedPayloadHeader = 24;
inline constexpr size_t kPlacedPayloadRow = 32;

inline uint64_t placed_registry_hash(
    const std::vector<PlacedBuilding>& sorted) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  for (const PlacedBuilding& b : sorted) {
    mix(static_cast<uint64_t>(b.district));
    mix(static_cast<uint64_t>(b.kind));
    mix(static_cast<uint64_t>(b.cell_x));
    mix(static_cast<uint64_t>(b.cell_z));
    mix(static_cast<uint64_t>(b.completed_tick));
    mix(b.auto_built ? 1 : 0);
  }
  return h;
}

// Order-independent registry hash for Sim/snapshot state:
// insertion (completion) order in memory vs canonical
// order on disk must hash identically.
inline uint64_t placed_registry_hash_canonical(
    const std::vector<PlacedBuilding>& registry) {
  std::vector<PlacedBuilding> sorted = registry;
  std::sort(sorted.begin(), sorted.end(),
            [](const PlacedBuilding& a,
               const PlacedBuilding& b) {
              if (a.district != b.district)
                return a.district < b.district;
              if (a.cell_z != b.cell_z)
                return a.cell_z < b.cell_z;
              return a.cell_x < b.cell_x;
            });
  return placed_registry_hash(sorted);
}

inline std::vector<uint8_t> encode_placed_registry(
    const std::vector<PlacedBuilding>& registry,
    int64_t district_count) {
  if (district_count < 0 ||
      district_count > kMaxPlacementDistricts ||
      static_cast<int64_t>(registry.size()) >
          kMaxPlacedBuildings)
    return {};
  std::vector<PlacedBuilding> sorted = registry;
  std::sort(sorted.begin(), sorted.end(),
            [](const PlacedBuilding& a,
               const PlacedBuilding& b) {
              if (a.district != b.district)
                return a.district < b.district;
              if (a.cell_z != b.cell_z)
                return a.cell_z < b.cell_z;
              return a.cell_x < b.cell_x;
            });
  for (size_t i = 0; i < sorted.size(); ++i) {
    if (!placed_building_valid(sorted[i], district_count))
      return {};
    if (i > 0 && sorted[i].district ==
                     sorted[i - 1].district &&
        sorted[i].cell_z == sorted[i - 1].cell_z &&
        sorted[i].cell_x == sorted[i - 1].cell_x)
      return {};  // duplicate anchor
  }
  std::vector<uint8_t> out = {'A', 'V', 'P', 'B'};
  auto put = [&](uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put(1, 2); put(0, 2);
  put(static_cast<uint64_t>(district_count), 4);
  put(static_cast<uint64_t>(sorted.size()), 4);
  put(placed_registry_hash(sorted), 8);
  for (const PlacedBuilding& b : sorted) {
    put(static_cast<uint64_t>(
            static_cast<uint32_t>(b.district)), 4);
    put(static_cast<uint64_t>(
            static_cast<uint32_t>(b.kind)), 4);
    put(static_cast<uint64_t>(
            static_cast<uint32_t>(b.cell_x)), 4);
    put(static_cast<uint64_t>(
            static_cast<uint32_t>(b.cell_z)), 4);
    put(static_cast<uint64_t>(b.completed_tick), 8);
    put(b.auto_built ? 1 : 0, 1);
    put(0, 7);
  }
  return out;
}

inline std::optional<std::vector<PlacedBuilding>>
decode_placed_registry(const uint8_t* data, size_t size,
                       int64_t district_count) {
  if (!data || size < kPlacedPayloadHeader ||
      district_count < 0 ||
      district_count > kMaxPlacementDistricts)
    return std::nullopt;
  if (std::memcmp(data, "AVPB", 4) != 0) return std::nullopt;
  auto get = [&](size_t off, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; --i)
      v = (v << 8) | data[off + static_cast<size_t>(i)];
    return v;
  };
  if (get(4, 2) != 1 || get(6, 2) != 0) return std::nullopt;
  if (get(8, 4) != static_cast<uint64_t>(district_count))
    return std::nullopt;
  const uint64_t count = get(12, 4);
  if (count > static_cast<uint64_t>(kMaxPlacedBuildings))
    return std::nullopt;
  if (size != kPlacedPayloadHeader +
                  static_cast<size_t>(count) *
                      kPlacedPayloadRow)
    return std::nullopt;
  std::vector<PlacedBuilding> out;
  out.reserve(static_cast<size_t>(count));
  for (uint64_t i = 0; i < count; ++i) {
    const size_t off = kPlacedPayloadHeader +
                       static_cast<size_t>(i) *
                           kPlacedPayloadRow;
    PlacedBuilding b;
    b.district = static_cast<int32_t>(get(off, 4));
    b.kind = static_cast<int32_t>(get(off + 4, 4));
    b.cell_x = static_cast<int32_t>(get(off + 8, 4));
    b.cell_z = static_cast<int32_t>(get(off + 12, 4));
    b.completed_tick =
        static_cast<int64_t>(get(off + 16, 8));
    const uint64_t auto_flag = get(off + 24, 1);
    if (auto_flag > 1 || get(off + 25, 7) != 0)
      return std::nullopt;
    b.auto_built = auto_flag == 1;
    if (!placed_building_valid(b, district_count))
      return std::nullopt;
    if (!out.empty()) {
      const PlacedBuilding& p = out.back();
      const bool after =
          b.district > p.district ||
          (b.district == p.district &&
           (b.cell_z > p.cell_z ||
            (b.cell_z == p.cell_z &&
             b.cell_x > p.cell_x)));
      if (!after) return std::nullopt;  // order/duplicate
    }
    out.push_back(b);
  }
  if (placed_registry_hash(out) != get(16, 8))
    return std::nullopt;
  return out;
}

// ADR 0021 slice 2a: placement payload codec "AVPL" v1 for
// snapshot v17: magic | u16 version=1 | u16 reserved=0 |
// u32 district_count | u32 total_occupied | u64 hash |
// district_count * 64 u64 occupancy words then the same
// count of reservation words (little-endian).
// Decode fails closed on any mismatch: exact length,
// district cap, total == popcount, hash == grid hash.
inline constexpr size_t kPlacementPayloadHeader = 24;

inline std::vector<uint8_t> encode_placement(
    const PlacementGrid& g) {
  std::vector<uint8_t> out;
  out.reserve(kPlacementPayloadHeader + g.words().size() * 16);
  auto put = [&](uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  out.insert(out.end(), {'A', 'V', 'P', 'L'});
  put(1, 2); put(0, 2);
  put(static_cast<uint64_t>(g.district_count()), 4);
  put(static_cast<uint64_t>(g.total_occupied()), 4);
  put(g.hash(), 8);
  for (uint64_t w : g.words()) put(w, 8);
  for (uint64_t w : g.reserved_words()) put(w, 8);
  return out;
}

inline std::optional<PlacementGrid> decode_placement(
    const uint8_t* data, size_t size) {
  if (!data || size < kPlacementPayloadHeader) return std::nullopt;
  if (std::memcmp(data, "AVPL", 4) != 0) return std::nullopt;
  auto get = [&](size_t off, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; --i)
      v = (v << 8) | data[off + static_cast<size_t>(i)];
    return v;
  };
  if (get(4, 2) != 1 || get(6, 2) != 0) return std::nullopt;
  const uint64_t districts = get(8, 4);
  const uint64_t total = get(12, 4);
  const uint64_t hash = get(16, 8);
  if (districts > static_cast<uint64_t>(kMaxPlacementDistricts))
    return std::nullopt;
  const size_t words = static_cast<size_t>(districts) *
                       PlacementGrid::words_per_district();
  if (size != kPlacementPayloadHeader + words * 16)
    return std::nullopt;
  std::vector<uint64_t> w;
  std::vector<uint64_t> r;
  w.reserve(words);
  r.reserve(words);
  for (size_t i = 0; i < words; ++i)
    w.push_back(get(kPlacementPayloadHeader + i * 8, 8));
  for (size_t i = 0; i < words; ++i)
    r.push_back(
        get(kPlacementPayloadHeader + (words + i) * 8, 8));
  auto g = PlacementGrid::from_words(
      static_cast<int64_t>(districts), std::move(w),
      std::move(r));
  if (districts > 0 && g.district_count() == 0)
    return std::nullopt;
  if (static_cast<uint64_t>(g.total_occupied()) != total)
    return std::nullopt;
  if (g.hash() != hash) return std::nullopt;
  return g;
}

}  // namespace astivale::sim
