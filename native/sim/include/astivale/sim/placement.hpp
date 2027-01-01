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

// ADR 0021 slice 2a: placement payload codec "AVPL" v1 for
// snapshot v17: magic | u16 version=1 | u16 reserved=0 |
// u32 district_count | u32 total_occupied | u64 hash |
// district_count * 64 u64 occupancy words then the same
// count of reservation words (little-endian).
// Decode fails closed on any mismatch: exact length,
// district cap, total == popcount, hash == grid hash.
inline constexpr int64_t kMaxPlacementDistricts = 4096;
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
