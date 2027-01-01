#pragma once
#include <cmath>
#include <cstdint>
#include <optional>

namespace astivale::sim {

// ADR 0013 slice 1: district geography pure core. Districts
// sit on a square grid of district cells; new districts take
// the next cell of a square spiral by creation order, so a
// founding district is the centre (0,0) and growth rings
// outward deterministically on every device. Positions are
// saved state (snapshot v14); distance is Manhattan in cells.
struct GridCell {
  int32_t x = 0;
  int32_t y = 0;
};

// Spiral index -> cell. Walk: R1 U1 L2 D2 R3 U3 ... so index
// 0=(0,0), 1=(1,0), 2=(1,1), 3=(0,1), 4=(-1,1), 5=(-1,0),
// 6=(-1,-1), 7=(0,-1), 8=(1,-1), 9=(2,-1). Ring r starts at
// index (2r-1)^2 on cell (r, -(r-1)), climbs the right side,
// then left, down, and right to (r,-r) at index (2r+1)^2-1.
// Closed form (integer sqrt by correction), O(1) per call so
// decoding a large table stays linear. Negative index fails
// closed to the centre cell.
inline GridCell spiral_cell(int64_t index) {
  if (index <= 0) return {0, 0};
  // r = ceil((sqrt(index+1)-1)/2); double sqrt is only an
  // approximation, corrected exactly with integer checks.
  int64_t root = static_cast<int64_t>(
      std::sqrt(static_cast<double>(index + 1)));
  while (static_cast<__int128>(root + 1) * (root + 1) <=
         index + 1)
    ++root;
  while (static_cast<__int128>(root) * root > index + 1)
    --root;
  int64_t r = root / 2;
  if ((2 * r + 1) * (2 * r + 1) <= index) ++r;
  if (r < 1) r = 1;
  const int64_t ring_start = (2 * r - 1) * (2 * r - 1);
  int64_t step = index - ring_start;  // 0..8r-1
  int64_t x = r;
  int64_t y = -(r - 1);
  const int64_t up = 2 * r - 1;
  if (step <= up) {
    y += step;
  } else if (step <= up + 2 * r) {
    y = r;
    x = r - (step - up);
  } else if (step <= up + 4 * r) {
    x = -r;
    y = r - (step - up - 2 * r);
  } else {
    y = -r;
    x = -r + (step - up - 4 * r);
  }
  return {static_cast<int32_t>(x), static_cast<int32_t>(y)};
}

// Manhattan distance in district cells, exact; saturates
// only for hostile coordinates near int32 extremes.
inline int64_t grid_distance(GridCell a, GridCell b) {
  const int64_t dx = static_cast<int64_t>(a.x) - b.x;
  const int64_t dy = static_cast<int64_t>(a.y) - b.y;
  return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
}

// Inverse of spiral_cell: cell -> creation index. Ring
// r = max(|x|,|y|); walk the same four sides. Exact for all
// int32 cells (index fits int64). Host-tested round-trip
// against spiral_cell for the first 10000 indices plus
// ring corners. Used by tap picking (ADR 0019 slice 3):
// ground point -> cell -> district id, fail closed when
// the index is beyond the districts that exist.
inline int64_t spiral_index(GridCell c) {
  const int64_t x = c.x, y = c.y;
  const int64_t ax = x < 0 ? -x : x;
  const int64_t ay = y < 0 ? -y : y;
  const int64_t r = ax > ay ? ax : ay;
  if (r == 0) return 0;
  const int64_t ring_start = (2 * r - 1) * (2 * r - 1);
  int64_t step;
  if (x == r && y > -r) {
    step = y + (r - 1);                    // right side, up
  } else if (y == r) {
    step = (2 * r - 1) + (r - x);          // top side, left
  } else if (x == -r) {
    step = (2 * r - 1) + 2 * r + (r - y);  // left side, down
  } else {
    step = (2 * r - 1) + 4 * r + (x + r);  // bottom, right
  }
  return ring_start + step;
}

// ADR 0019 slice 3: tap picking ground mapping. One
// district cell spans 512 m [GT, plan chunk size]; cell
// (0,0) is centred on the world origin, spiral y maps to
// +z. Fails closed (nullopt) on non-finite ground points,
// no districts, or a cell whose spiral index has no
// district yet -- tapping empty land selects nothing.
inline constexpr double kDistrictCellMetres = 512.0;
inline std::optional<int64_t> district_at_ground(
    double ground_x, double ground_z, int64_t district_count) {
  if (!std::isfinite(ground_x) || !std::isfinite(ground_z) ||
      district_count <= 0)
    return std::nullopt;
  const double cx = std::floor((ground_x + kDistrictCellMetres / 2) /
                               kDistrictCellMetres);
  const double cz = std::floor((ground_z + kDistrictCellMetres / 2) /
                               kDistrictCellMetres);
  if (cx < -100000.0 || cx > 100000.0 || cz < -100000.0 ||
      cz > 100000.0)
    return std::nullopt;
  const int64_t id = spiral_index({static_cast<int32_t>(cx),
                                   static_cast<int32_t>(cz)});
  if (id < 0 || id >= district_count) return std::nullopt;
  return id;
}

// ADR 0013 slice 2: commute discount by distance band [GT]:
// 1000/(1+d) milli, so local jobs count full, a neighbour
// cell half, two cells a third. Employment access reads
// jobs through this discount; hiring itself is
// distance-ordered (nearest surplus first) in cohorts.hpp.
inline int64_t commute_discount_milli(int64_t distance) {
  if (distance < 0) distance = 0;
  return 1000 / (1 + distance);
}

// ADR 0013 slice 3: centrality from distance to the
// population-weighted city centre, in milli-cells so the
// centre need not sit on a cell: 1000 at the centre, 500
// one cell away, 333 at two [GT], same band shape as the
// commute discount. Derived, never stored.
inline int64_t centrality_milli(int64_t distance_milli_cells) {
  if (distance_milli_cells < 0) distance_milli_cells = 0;
  return 1000000 / (1000 + distance_milli_cells);
}

}  // namespace astivale::sim
