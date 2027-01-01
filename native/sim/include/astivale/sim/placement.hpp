#pragma once
// ADR 0021 slice 1: cell-level placement pure core. The sim
// stays aggregate; placement records where the player put
// things at 8 m cell granularity inside each 512 m district
// cell (64x64 cells per district), feeding district
// capacity/construction in slice 2. Occupancy is a bitmap;
// every operation fails closed on hostile input with no
// mutation. Deterministic, integer-only, never presentation.
#include <cmath>
#include <cstdint>
#include <optional>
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
               0) {}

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

  int64_t occupied_count(int64_t district) const {
    if (district < 0 || district >= districts_) return 0;
    int64_t n = 0;
    const size_t base =
        static_cast<size_t>(district) * kWordsPerDistrict;
    for (size_t i = 0; i < kWordsPerDistrict; ++i)
      n += __builtin_popcountll(words_[base + i]);
    return n;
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
    return h;
  }

 private:
  static constexpr size_t kWordsPerDistrict =
      static_cast<size_t>(kPlacementCellsPerDistrict / 64);  // 64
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
  int64_t total_ = 0;
};

}  // namespace astivale::sim
