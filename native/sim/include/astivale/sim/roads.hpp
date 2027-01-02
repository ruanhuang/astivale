#pragma once
// ADR 0023 slice 1: road cells pure core. Roads live on
// the same 8 m placement cells inside each 512 m district
// (ADR 0021) but in their own bitmap, so a road cell can
// never also hold a building: every add validates against
// the PlacementGrid (occupied + reserved) and fails
// closed atomically. Deterministic, integer-only; no sim
// state, save format or presentation yet.
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

#include "astivale/sim/placement.hpp"

namespace astivale::sim {

// Treasury cost per newly paved cell [GT]; re-paving an
// existing road cell is free (idempotent drags).
inline constexpr int64_t kRoadCostPerCell = 2;

class RoadGrid {
 public:
  explicit RoadGrid(int64_t district_count)
      : districts_(district_count > 0 ? district_count : 0),
        words_(static_cast<size_t>(districts_) *
                   kWordsPerDistrict,
               0) {}

  // Rebuild from serialized words (snapshot v19 AVRD);
  // size mismatch fails closed to an empty grid.
  static RoadGrid from_words(int64_t district_count,
                             std::vector<uint64_t> words) {
    RoadGrid g(district_count);
    if (words.size() != g.words_.size())
      return RoadGrid(0);
    g.words_ = std::move(words);
    for (uint64_t w : g.words_)
      g.total_ += __builtin_popcountll(w);
    return g;
  }

  int64_t district_count() const { return districts_; }
  int64_t total_cells() const { return total_; }

  bool is_road(int64_t district, int64_t x, int64_t z) const {
    const auto idx = index(district, x, z);
    if (!idx) return false;
    return (words_[*idx / 64] >> (*idx % 64)) & 1ULL;
  }

  int64_t road_count(int64_t district) const {
    if (district < 0 || district >= districts_) return 0;
    int64_t n = 0;
    const size_t base =
        static_cast<size_t>(district) * kWordsPerDistrict;
    for (size_t i = 0; i < kWordsPerDistrict; ++i)
      n += __builtin_popcountll(words_[base + i]);
    return n;
  }

  // Cells an L-shaped segment (horizontal leg first, then
  // vertical; the corner counted once) would newly pave,
  // or nullopt when any cell is out of range or blocked
  // by a building/reservation. Never mutates. A segment
  // may cross existing road freely (junctions).
  std::optional<int64_t> quote_segment(
      const PlacementGrid& buildings, int64_t district,
      int64_t x0, int64_t z0, int64_t x1, int64_t z1) const {
    if (buildings.district_count() != districts_)
      return std::nullopt;
    // Endpoints in range bounds the whole L inside the
    // district and rejects hostile coordinates up front
    // (no unbounded walk).
    if (!index(district, x0, z0) || !index(district, x1, z1))
      return std::nullopt;
    int64_t fresh = 0;
    bool ok = true;
    for_each_segment_cell(district, x0, z0, x1, z1,
                          [&](int64_t x, int64_t z) {
                            if (!index(district, x, z) ||
                                buildings.occupied(district, x, z) ||
                                buildings.reserved(district, x, z))
                              ok = false;
                            else if (!is_road(district, x, z))
                              ++fresh;
                          });
    if (!ok) return std::nullopt;
    return fresh;
  }

  // Pave the segment; returns newly paved cells, or
  // nullopt with no mutation when quote_segment fails.
  std::optional<int64_t> add_segment(
      const PlacementGrid& buildings, int64_t district,
      int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
    const auto fresh =
        quote_segment(buildings, district, x0, z0, x1, z1);
    if (!fresh) return std::nullopt;
    for_each_segment_cell(district, x0, z0, x1, z1,
                          [&](int64_t x, int64_t z) {
                            const auto idx = index(district, x, z);
                            uint64_t& word = words_[*idx / 64];
                            const uint64_t bit = 1ULL << (*idx % 64);
                            if (!(word & bit)) {
                              word |= bit;
                              ++total_;
                            }
                          });
    return fresh;
  }

  // Pave at most max_fresh new cells of the segment, in
  // segment order (existing road cells are free and never
  // stop the walk); stops at the first fresh cell past
  // the budget. Returns newly paved cells, or nullopt
  // with no mutation when the segment is blocked/invalid
  // (quote first). Treasury partial paving (ADR 0023
  // slice 2a) builds on this.
  std::optional<int64_t> add_segment_upto(
      const PlacementGrid& buildings, int64_t district,
      int64_t x0, int64_t z0, int64_t x1, int64_t z1,
      int64_t max_fresh) {
    if (!quote_segment(buildings, district, x0, z0, x1, z1))
      return std::nullopt;
    if (max_fresh < 0) max_fresh = 0;
    int64_t paved = 0;
    bool stopped = false;
    for_each_segment_cell(district, x0, z0, x1, z1,
                          [&](int64_t x, int64_t z) {
                            if (stopped ||
                                is_road(district, x, z))
                              return;
                            if (paved >= max_fresh) {
                              stopped = true;
                              return;
                            }
                            const auto idx =
                                index(district, x, z);
                            words_[*idx / 64] |=
                                1ULL << (*idx % 64);
                            ++total_;
                            ++paved;
                          });
    return paved;
  }

  // Unpave one road cell; false when not road/invalid.
  bool remove_cell(int64_t district, int64_t x, int64_t z) {
    const auto idx = index(district, x, z);
    if (!idx || !is_road(district, x, z)) return false;
    words_[*idx / 64] &= ~(1ULL << (*idx % 64));
    --total_;
    return true;
  }

  // Street frontage: any 4-neighbour of the footprint
  // rect is road. Hostile rects simply have no frontage.
  bool has_frontage(int64_t district, int64_t x, int64_t z,
                    int64_t w, int64_t d) const {
    if (w <= 0 || d <= 0 || w > 8 || d > 8) return false;
    for (int64_t dz = -1; dz <= d; ++dz)
      for (int64_t dx = -1; dx <= w; ++dx) {
        const bool inside = dx >= 0 && dx < w && dz >= 0 && dz < d;
        const bool corner =
            (dx == -1 || dx == w) && (dz == -1 || dz == d);
        if (inside || corner) continue;
        if (is_road(district, x + dx, z + dz)) return true;
      }
    return false;
  }

  // Connected road components in one district (4-way).
  // 0 when the district has no road or is invalid; a
  // fragmented network reads > 1 for the HUD later.
  int64_t component_count(int64_t district) const {
    if (district < 0 || district >= districts_) return 0;
    std::vector<uint64_t> seen(kWordsPerDistrict, 0);
    int64_t components = 0;
    for (int64_t z = 0; z < kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < kPlacementCellsPerSide; ++x) {
        if (!is_road(district, x, z)) continue;
        const int64_t cell = z * kPlacementCellsPerSide + x;
        if ((seen[cell / 64] >> (cell % 64)) & 1ULL) continue;
        ++components;
        // Iterative flood fill, bounded by district cells.
        std::vector<int64_t> stack{cell};
        seen[cell / 64] |= 1ULL << (cell % 64);
        while (!stack.empty()) {
          const int64_t c = stack.back();
          stack.pop_back();
          const int64_t cx = c % kPlacementCellsPerSide;
          const int64_t cz = c / kPlacementCellsPerSide;
          const int64_t nx[4] = {cx - 1, cx + 1, cx, cx};
          const int64_t nz[4] = {cz, cz, cz - 1, cz + 1};
          for (int i = 0; i < 4; ++i) {
            if (!is_road(district, nx[i], nz[i])) continue;
            const int64_t n =
                nz[i] * kPlacementCellsPerSide + nx[i];
            if ((seen[n / 64] >> (n % 64)) & 1ULL) continue;
            seen[n / 64] |= 1ULL << (n % 64);
            stack.push_back(n);
          }
        }
      }
    return components;
  }



  // Any road cell on district boundary (future external
  // connection / neighbouring district link).
  bool touches_edge(int64_t district) const {
    const int64_t last = kPlacementCellsPerSide - 1;
    for (int64_t i = 0; i < kPlacementCellsPerSide; ++i)
      if (is_road(district, i, 0) || is_road(district, i, last) ||
          is_road(district, 0, i) || is_road(district, last, i))
        return true;
    return false;
  }

  int64_t largest_component_cells(int64_t district) const {
    if (district < 0 || district >= districts_) return 0;
    std::vector<uint64_t> seen(kWordsPerDistrict, 0);
    int64_t best = 0;
    for (int64_t z = 0; z < kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < kPlacementCellsPerSide; ++x) {
        if (!is_road(district, x, z)) continue;
        const int64_t cell = z * kPlacementCellsPerSide + x;
        if ((seen[cell / 64] >> (cell % 64)) & 1ULL) continue;
        int64_t size = 0;
        std::vector<int64_t> stack{cell};
        seen[cell / 64] |= 1ULL << (cell % 64);
        while (!stack.empty()) {
          const int64_t c = stack.back(); stack.pop_back(); ++size;
          const int64_t cx = c % kPlacementCellsPerSide;
          const int64_t cz = c / kPlacementCellsPerSide;
          const int64_t nx[4] = {cx - 1, cx + 1, cx, cx};
          const int64_t nz[4] = {cz, cz, cz - 1, cz + 1};
          for (int i = 0; i < 4; ++i) {
            if (!is_road(district, nx[i], nz[i])) continue;
            const int64_t n = nz[i] * kPlacementCellsPerSide + nx[i];
            if ((seen[n / 64] >> (n % 64)) & 1ULL) continue;
            seen[n / 64] |= 1ULL << (n % 64);
            stack.push_back(n);
          }
        }
        if (size > best) best = size;
      }
    return best;
  }

  const std::vector<uint64_t>& words() const { return words_; }

  // L-segment cells in paving order (horizontal leg
  // first, corner once) for drag preview (slice 3b).
  // Empty when either endpoint is outside the district
  // grid (fail closed, bounded walk).
  static std::vector<std::pair<int64_t, int64_t>>
  segment_cells(int64_t x0, int64_t z0, int64_t x1,
                int64_t z1) {
    std::vector<std::pair<int64_t, int64_t>> out;
    auto in = [](int64_t v) {
      return v >= 0 && v < kPlacementCellsPerSide;
    };
    if (!in(x0) || !in(z0) || !in(x1) || !in(z1))
      return out;
    for_each_segment_cell(0, x0, z0, x1, z1,
                          [&](int64_t x, int64_t z) {
                            out.emplace_back(x, z);
                          });
    return out;
  }

  uint64_t hash() const {
    uint64_t h = 1469598103934665603ULL;
    for (uint64_t word : words_) {
      h ^= word + 0x9e3779b97f4a7c15ULL;
      h *= 1099511628211ULL;
    }
    return h;
  }

 private:
  static constexpr int64_t kWordsPerDistrict =
      kPlacementCellsPerDistrict / 64;  // 64

  std::optional<int64_t> index(int64_t district, int64_t x,
                               int64_t z) const {
    if (district < 0 || district >= districts_ || x < 0 ||
        z < 0 || x >= kPlacementCellsPerSide ||
        z >= kPlacementCellsPerSide)
      return std::nullopt;
    return district * kPlacementCellsPerDistrict +
           z * kPlacementCellsPerSide + x;
  }

  template <typename Fn>
  static void for_each_segment_cell(int64_t /*district*/,
                                    int64_t x0, int64_t z0,
                                    int64_t x1, int64_t z1,
                                    Fn&& fn) {
    const int64_t step_x = x1 >= x0 ? 1 : -1;
    for (int64_t x = x0;; x += step_x) {
      fn(x, z0);
      if (x == x1) break;
    }
    const int64_t step_z = z1 >= z0 ? 1 : -1;
    for (int64_t z = z0 + step_z;; z += step_z) {
      if (z1 == z0) break;
      fn(x1, z);
      if (z == z1) break;
    }
  }

  int64_t districts_ = 0;
  std::vector<uint64_t> words_;
  int64_t total_ = 0;
};



// ADR 0023 slice 4b: road access development factor
// [GT]. No streets develops at 700 milli (never stalls);
// coverage saturates at 128 road cells/district and a
// fully connected network adds up to 150 milli scaled by
// coverage, so one isolated cell cannot earn the bonus.
// Range [700,1150]; hostile counts clamp to no-road.
inline int64_t road_access_factor_milli(int64_t road_cells,
                                       int64_t largest_component) {
  if (road_cells <= 0 || largest_component <= 0) return 700;
  if (largest_component > road_cells)
    largest_component = road_cells;
  const int64_t coverage =
      road_cells >= 128 ? 1000 : road_cells * 1000 / 128;
  const int64_t connected = largest_component * 1000 / road_cells;
  return 700 + coverage * 300 / 1000 +
         coverage * connected * 150 / 1000000;
}

// ADR 0023 slice 4c: edge-connection migration bonus
// [GT]. A road network reaching the district boundary
// is the outside-world link: up to +40 milli utility,
// scaled by coverage (saturates 128 cells) and by the
// largest component share, so a lone edge stub earns
// ~0. No edge contact / hostile counts earn 0.
inline int64_t edge_connection_bonus_milli(
    bool touches_edge, int64_t road_cells,
    int64_t largest_component) {
  if (!touches_edge || road_cells <= 0 ||
      largest_component <= 0)
    return 0;
  if (largest_component > road_cells)
    largest_component = road_cells;
  const int64_t coverage =
      road_cells >= 128 ? 1000 : road_cells * 1000 / 128;
  const int64_t connected = largest_component * 1000 / road_cells;
  return coverage * connected * 40 / 1000000;
}

// Player-facing road reading for one district (HUD/log):
// the same numbers the rules use, in one place so the
// shell never recomputes access/edge differently from
// zoning demand and migration. Hostile district reads
// as no roads (access floor, no edge bonus).
struct RoadReading {
  int64_t cells = 0;
  int64_t components = 0;
  int64_t access_milli = 700;
  int64_t edge_bonus_milli = 0;
};
inline RoadReading road_reading(const RoadGrid& roads,
                                int64_t district) {
  RoadReading r;
  if (district < 0 || district >= roads.district_count())
    return r;
  r.cells = roads.road_count(district);
  r.components = roads.component_count(district);
  const int64_t largest =
      roads.largest_component_cells(district);
  r.access_milli =
      road_access_factor_milli(r.cells, largest);
  r.edge_bonus_milli = edge_connection_bonus_milli(
      roads.touches_edge(district), r.cells, largest);
  return r;
}

// ADR 0023 slice 4: zoning claim anchor that respects
// roads. Same seeded-scatter selection as
// find_free_anchor (smallest splitmix64 hash), but an
// anchor whose rect covers any road cell is never
// chosen (roads/buildings mutual exclusion -- the plain
// allocator could reserve over a road), and anchors
// with street frontage win over anchors without: layout
// starts to matter, while a district with no roads (or
// no frontage left) falls back to plain scatter so
// development never stalls waiting for streets [GT].
// Nullopt when no non-road rect fits / hostile size.
inline std::optional<PlacementCell> find_frontage_anchor(
    const PlacementGrid& grid, const RoadGrid& roads,
    int64_t district, int64_t w, int64_t d, uint64_t seed) {
  if (w < 1 || d < 1 || w > 8 || d > 8 || district < 0 ||
      district >= grid.district_count() ||
      district >= roads.district_count())
    return std::nullopt;
  auto mix = [](uint64_t v) {
    v += 0x9e3779b97f4a7c15ull;
    v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ull;
    v = (v ^ (v >> 27)) * 0x94d049bb133111ebull;
    return v ^ (v >> 31);
  };
  std::optional<PlacementCell> best_any, best_front;
  uint64_t hash_any = ~uint64_t{0}, hash_front = ~uint64_t{0};
  for (int64_t z = 0; z + d <= kPlacementCellsPerSide; ++z)
    for (int64_t x = 0; x + w <= kPlacementCellsPerSide; ++x) {
      if (!grid.can_reserve_rect(district, x, z, w, d))
        continue;
      bool on_road = false;
      for (int64_t dz = 0; dz < d && !on_road; ++dz)
        for (int64_t dx = 0; dx < w; ++dx)
          if (roads.is_road(district, x + dx, z + dz))
            on_road = true;
      if (on_road) continue;
      const uint64_t h = mix(
          seed ^ mix(static_cast<uint64_t>(district) *
                         0x100000001b3ull +
                     static_cast<uint64_t>(z) * 64 +
                     static_cast<uint64_t>(x)));
      if (!best_any || h < hash_any) {
        best_any = PlacementCell{district, x, z};
        hash_any = h;
      }
      if (roads.has_frontage(district, x, z, w, d) &&
          (!best_front || h < hash_front)) {
        best_front = PlacementCell{district, x, z};
        hash_front = h;
      }
    }
  return best_front ? best_front : best_any;
}

// ADR 0023 slice 2b: road payload codec "AVRD" v1
// (snapshot v19 embeds it after AVPB; v18 saves have no
// roads and migrate empty). Header 24: magic | u16 ver=1
// | u16 reserved=0 | u32 district_count | u32 total_cells
// | u64 hash, then district_count * 64 u64 words (LE).
// Decode fails closed: exact length, district cap, total
// == popcount, hash == grid hash, district count equal
// to the placement grid's.
inline constexpr size_t kRoadPayloadHeader = 24;

inline std::vector<uint8_t> encode_roads(const RoadGrid& g) {
  if (g.district_count() < 0 ||
      g.district_count() > kMaxPlacementDistricts)
    return {};
  std::vector<uint8_t> out = {'A', 'V', 'R', 'D'};
  auto put = [&](uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i)
      out.push_back(static_cast<uint8_t>(v >> (8 * i)));
  };
  put(1, 2); put(0, 2);
  put(static_cast<uint64_t>(g.district_count()), 4);
  put(static_cast<uint64_t>(g.total_cells()), 4);
  put(g.hash(), 8);
  for (uint64_t w : g.words()) put(w, 8);
  return out;
}

inline std::optional<RoadGrid> decode_roads(
    const uint8_t* data, size_t size,
    int64_t district_count) {
  if (!data || size < kRoadPayloadHeader ||
      district_count < 0 ||
      district_count > kMaxPlacementDistricts)
    return std::nullopt;
  if (std::memcmp(data, "AVRD", 4) != 0) return std::nullopt;
  auto get = [&](size_t off, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; --i)
      v = (v << 8) | data[off + static_cast<size_t>(i)];
    return v;
  };
  if (get(4, 2) != 1 || get(6, 2) != 0) return std::nullopt;
  if (get(8, 4) != static_cast<uint64_t>(district_count))
    return std::nullopt;
  const size_t words = static_cast<size_t>(district_count) *
                       (kPlacementCellsPerDistrict / 64);
  if (size != kRoadPayloadHeader + words * 8)
    return std::nullopt;
  std::vector<uint64_t> w;
  w.reserve(words);
  for (size_t i = 0; i < words; ++i)
    w.push_back(get(kRoadPayloadHeader + i * 8, 8));
  RoadGrid g = RoadGrid::from_words(district_count, std::move(w));
  if (g.district_count() != district_count ||
      g.total_cells() != static_cast<int64_t>(get(12, 4)) ||
      g.hash() != get(16, 8))
    return std::nullopt;
  return g;
}

// Roads/buildings cross-check: same district count, no
// road cell under a building or reservation.
inline bool roads_consistent(const RoadGrid& roads,
                             const PlacementGrid& buildings) {
  if (roads.district_count() != buildings.district_count())
    return false;
  for (int64_t d = 0; d < roads.district_count(); ++d)
    for (int64_t z = 0; z < kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < kPlacementCellsPerSide; ++x)
        if (roads.is_road(d, x, z) &&
            (buildings.occupied(d, x, z) ||
             buildings.reserved(d, x, z)))
          return false;
  return true;
}

}  // namespace astivale::sim
