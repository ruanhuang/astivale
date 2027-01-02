#pragma once
// Phase 0 P3: deterministic instanced-city scene generation.
// Presentation-only data (floats allowed here, never in sim). Same
// seed + count always yields the same instances on any device, so
// device soak runs are comparable.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "astivale/sim/geography.hpp"
#include "astivale/sim/placement.hpp"
#include "astivale/sim/roads.hpp"

namespace astivale::render {

struct Instance {
  float pos[3];    // world metres, base corner
  float scale[3];  // world metres
  uint32_t seed;   // colour seed for the shader palette
};
static_assert(sizeof(Instance) == 28, "instance stride must match shader");

// Backdrop seed flag (ADR 0025 foreground readability,
// 2027-01-02): standing decorative instances carry bit 31
// so the shader desaturates/darkens the backdrop while
// player buildings (bit clear) keep full palette colour.
// Sentinel seeds 0xfffffffc..ff sit above this range and
// are matched first in the shader.
inline constexpr uint32_t kBackdropSeedBit = 0x80000000u;
inline constexpr uint32_t kProjectionSeedBit = 0x40000000u;  // 8r, below

inline uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}

// Grid city centred on origin, 22 m pitch with a 16 m avenue
// gap every 8 blocks so streets read from altitude instead of a
// dense noise field. Footprints 10-15 m leave visible street
// space; heights quantise to 3.2 m floors (min 2), fall off
// quadratically from the centre and gain a downtown tower
// boost (presentation exaggeration: at true scale a 90 m
// building in a 3.8 km grid reads as a flat slab from the
// orbit camera, emulator screenshot 2027-01-01). Rows derive
// from count, so any count stays centred. Deterministic in
// (count, seed); presentation only, never sim state.
// District ids whose playable plots clear the backdrop.
// Founding city is districts 0+1; expansion passes its live
// DistrictTable ids so a newly founded district never sits
// buried in decorative towers (dynamic clearing, ADR 0025).
// Hostile lists are capped; negative ids are ignored.
inline std::vector<Instance> make_city_scene(
    uint32_t count, uint32_t seed,
    const std::vector<int64_t>& district_ids) {
  std::vector<Instance> out;
  out.reserve(count);
  // Square-ish grid: the old fixed 160 columns made 12k
  // instances a 3.8 x 1.8 km slab that read as a flat texture
  // from the orbit camera (emulator run 53137958956).
  const uint32_t cols = count == 0 ? 1
      : static_cast<uint32_t>(std::ceil(std::sqrt(
            static_cast<double>(count))));
  const uint32_t rows = count == 0 ? 0 : (count + cols - 1) / cols;
  auto axis_pos = [](uint32_t g, uint32_t n) {
    // Cell pitch 22 m plus avenue gaps; centre on the grid span.
    const float span = static_cast<float>(n - 1) * 22.0f +
                       static_cast<float>((n - 1) / 8) * 16.0f;
    return static_cast<float>(g) * 22.0f +
           static_cast<float>(g / 8) * 16.0f - span * 0.5f;
  };
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t gx = i % cols;
    const uint32_t gz = i / cols;
    const uint32_t h = hash32(seed + i * 2654435761u);
    const float cx = cols > 1
        ? (static_cast<float>(gx) / static_cast<float>(cols - 1)) * 2.0f - 1.0f
        : 0.0f;
    const float cz = rows > 1
        ? (static_cast<float>(gz) / static_cast<float>(rows - 1)) * 2.0f - 1.0f
        : 0.0f;
    const float centre = 1.0f - (cx * cx + cz * cz) * 0.5f;
    const float u = static_cast<float>(h % 1000) / 1000.0f;
    const float u2 = static_cast<float>((h >> 10) % 1000) / 1000.0f;
    // Skewed height distribution (diagnosis 2027-01-01, host
    // stats at 12k: old formula median 57.6 m, mean 74 m --
    // the whole city was a uniformly tall slab; at 33 deg
    // camera elevation a 100 m building occludes ~7 rows
    // behind it, so only roofs read and the skyline never
    // silhouetted). Real cities are mostly low with rare
    // towers: u^3 skew + cubic centre falloff keeps suburbs
    // 2-6 floors, downtown towers stay tall. Presentation
    // only; sim heights do not exist yet.
    const float shape = u * u * u;
    const float base = 6.0f + shape * 70.0f;  // 6..76 m
    const float fall = 0.10f + 0.90f * centre * centre * centre;
    float raw_height = base * fall;
    if (centre > 0.8f)  // downtown towers, rare and tall
      raw_height += (centre - 0.8f) * 1800.0f * u2 * u2;
    raw_height *= 1.6f;  // presentation exaggeration
    // Skyline framing 3200/900 (run 53156494223) still read
    // as a flat diamond: at ~16 deg each row occludes the
    // next, so the silhouette is the far edge unless
    // downtown towers clear the whole occluding slope.
    // Taller cap + wider tower footprints (below) make
    // downtown read as vertical bars, presentation only.
    if (raw_height > 650.0f) raw_height = 650.0f;
    const uint32_t floors = raw_height < 6.4f
        ? 2u
        : static_cast<uint32_t>(raw_height / 3.2f + 0.5f);
    Instance in;
    in.pos[0] = axis_pos(gx, cols);
    in.pos[1] = 0.0f;
    in.pos[2] = axis_pos(gz, rows);
    // Footprints fill more of the 22 m pitch (14-19 m):
    // host projection 2027-01-01 showed 10-15 m blocks at
    // 3 km are 2 px roof flecks that merge into one slab;
    // wider blocks + 3-8 m streets read as a city grid.
    in.scale[0] = 14.0f + static_cast<float>((h >> 8) % 6);
    in.scale[1] = static_cast<float>(floors) * 3.2f;
    in.scale[2] = 14.0f + static_cast<float>((h >> 16) % 6);
    if (in.scale[1] > 150.0f) {
      // Tower footprint widens with height (max 19 m, still
      // inside the 22 m pitch) so towers are not 2 px flecks
      // at orbit distance.
      const float widen =
          (in.scale[1] - 150.0f) / 500.0f * 6.0f;
      in.scale[0] += widen > 6.0f ? 6.0f : widen;
      in.scale[2] += widen > 6.0f ? 6.0f : widen;
      if (in.scale[0] > 21.0f) in.scale[0] = 21.0f;
      if (in.scale[2] > 21.0f) in.scale[2] = 21.0f;
    }
    in.seed = h | kBackdropSeedBit;
    // Playable clearing (2027-01-02 readability audit): the
    // decorative city and the player's founding district
    // (512 m, centred on origin) occupied the same ground,
    // so placement buildings and roads were buried inside
    // decorative towers and every screenshot read as one
    // roof slab. Decorative instances whose centre falls
    // inside the founding district plus a margin become
    // flat ground tiles; the decorative city remains as a
    // backdrop skyline around the playable district.
    // Presentation only; instance count unchanged.
    const float ccx = in.pos[0] + in.scale[0] * 0.5f;
    const float ccz = in.pos[2] + in.scale[2] * 0.5f;
    // Every live district clears its 512 m plot + 32 m
    // margin; founding district 0 keeps the warm tint,
    // later districts the cooler seed 9 so boundaries read.
    bool in_plot = false;
    bool in_playable = false;
    bool in_founding = false;
    float nearest_r = 1e9f;
    const size_t n_ids = district_ids.size() > 64
        ? 64 : district_ids.size();
    for (size_t di = 0; di < n_ids; ++di) {
      if (district_ids[di] < 0) continue;
      const sim::GridCell cell = sim::spiral_cell(district_ids[di]);
      const float cx = static_cast<float>(cell.x) * 512.0f;
      const float cz = static_cast<float>(cell.y) * 512.0f;
      const float dx = ccx - cx, dz = ccz - cz;
      const float r = std::sqrt(dx * dx + dz * dz);
      if (r < nearest_r) nearest_r = r;
      if (dx > -288.0f && dx < 288.0f &&
          dz > -288.0f && dz < 288.0f) {
        in_plot = true;
        if (district_ids[di] == 0) in_founding = true;
      }
      if (dx >= -256.0f && dx <= 256.0f &&
          dz >= -256.0f && dz <= 256.0f)
        in_playable = true;
    }
    if (in_plot) {
      in.scale[1] = 0.2f;  // footprint kept: centre stable
      // Distinct warm plot tint (seed 8) vs dark backdrop
      // ground (seed 7): the playable district must read as
      // one town site against the backdrop, not blend into
      // thinned-backdrop ground tiles (ADR 0025).
      // Slice 8u plot border: margin-ring tiles (inside
      // the 288 m clearing, outside every 512 m playable
      // plot) take dark seed 12 so the playable union is
      // framed against backdrop ground instead of the warm
      // tint bleeding into it. Slice 8v checker: founding
      // interior alternates seed 13 per 4-block superblock
      // so the tan plot itself has block structure under
      // the projection houses (one flat tint read as a
      // carpet in founding screenshots).
      if (!in_playable) {
        in.seed = 12u;
      } else if ((gx / 4u + gz / 4u) % 2u == 1u) {
        // Slice 8aa: later districts checker too (seed 15,
        // cooler alt) so district 1+ plots are not one flat
        // tint beside the founding checker.
        in.seed = in_founding ? 13u : 15u;
      } else {
        in.seed = in_founding ? 8u : 9u;
      }
    } else {
      // Backdrop taper (2027-01-02): downtown-boosted towers
      // sat immediately outside the clearing (ring 400-800 m
      // averaged ~155 m, max 611 m), so foreground roofs
      // filled the attract frame and buried the founding
      // district. Cap height by distance from the clearing
      // edge: low suburbs beside the district, skyline only
      // further out. Cap stays floor-quantised.
      const float r = nearest_r;
      const float cap_m = 19.2f + (r > 288.0f ? (r - 288.0f) * 0.4f : 0.0f);
      float cap_floors = std::floor(cap_m / 3.2f);
      if (cap_floors < 4.0f) cap_floors = 4.0f;
      if (in.scale[1] > cap_floors * 3.2f)
        in.scale[1] = cap_floors * 3.2f;
      // Backdrop thinning (2027-01-02, attract 0.85/1800
      // screenshot 53232321605 still a roof carpet): 14-19 m
      // footprints on a 22 m pitch cover most of the ground,
      // so from above the backdrop is one solid slab however
      // heights taper. Deterministically flatten low backdrop
      // buildings to ground tiles so streets/ground separate
      // the blocks; towers (>120 m) always survive so the
      // skyline stays. Flatten share raised 55% -> 65% and
      // surviving low footprints shrink to 75% (centred)
      // after CI 53235793470: the projected founding town
      // read, but backdrop confetti still dominated the
      // frame edges around it.
      // Distance-graded thinning (ADR 0025 foreground):
      // the ring beside the plots is what fills the
      // attract frame's foreground (CI 53246277223 bottom
      // half dark roof carpet even at 65% flatten + 60%
      // footprints), so low buildings survive least near
      // the plots (15% within 550 m of a district centre,
      // 25% to 850 m) and at the old 35% further out
      // where they form the skyline backdrop instead.
      const uint32_t survive_pct =
          r <= 550.0f ? 10u : (r <= 850.0f ? 25u : 35u);
      if (in.scale[1] <= 120.0f &&
          hash32(h ^ 0x9e3779b9u) % 100u >= survive_pct) {
        in.scale[1] = 0.2f;
        // Two-tone superblock ground (ADR 0025 foreground):
        // one flat tint made the thinned foreground a single
        // grey carpet in CI 53241964729; alternate the tile
        // tint per 8-block superblock (avenue period) so
        // block structure reads at attract distance.
        // Avenue-edge tiles (flanking the 16 m gap after
        // every 8th block) take dark seed 11 so avenue
        // lines draw through the backdrop ground instead
        // of the two tones merging into one carpet.
        // One flank only (block 7 before the gap): both
        // flanks would darken 44% of ground tiles and
        // swamp the two tones; one flank is ~23%.
        const bool avenue_edge =
            gx % 8u == 7u || gz % 8u == 7u;
        in.seed = avenue_edge ? 11u
            : ((gx / 8u + gz / 8u) % 2u == 0u) ? 7u : 10u;
      } else if (in.scale[1] <= 120.0f) {
        // Surviving low footprints shrink to 60% (cap
        // 11.4 m on the 22 m pitch): at 75% the foreground
        // still read as one dark carpet in CI 53246277223
        // even after avenue-edge ground, because roof area
        // covered most of each pitch. Cap too: taper can
        // pull a widened tower footprint (up to 21 m) down
        // to low height.
        const float nx = in.scale[0] * 0.60f > 11.4f
            ? 11.4f : in.scale[0] * 0.60f;
        const float nz = in.scale[2] * 0.60f > 11.4f
            ? 11.4f : in.scale[2] * 0.60f;
        in.pos[0] += (in.scale[0] - nx) * 0.5f;
        in.pos[2] += (in.scale[2] - nz) * 0.5f;
        in.scale[0] = nx;
        in.scale[2] = nz;
      }
    }
    out.push_back(in);
  }
  return out;
}

// Founding-city convenience: districts 0+1 cleared.
inline std::vector<Instance> make_city_scene(uint32_t count,
                                             uint32_t seed) {
  return make_city_scene(count, seed, {0, 1});
}

// Unit box 0..1, 24 vertices, indexed. Winding convention
// (host-proven 2027-01-02, visual-streak investigation):
// each face is clockwise viewed from outside in right-handed
// world space (cross(b-a, c-a) = -normal), which projects to
// positive signed area in Vulkan framebuffer coordinates
// (y down, projection y-flipped) -- exactly what
// VK_FRONT_FACE_COUNTER_CLOCKWISE + back culling keeps for
// camera-facing faces. test_scene locks both facts so the
// streaks are never "fixed" by flipping winding blindly.
struct BoxVertex {
  float pos[3];
  float normal[3];
};
inline constexpr BoxVertex kUnitBox[] = {
    {{0, 0, 0}, {0, 0, -1}}, {{1, 0, 0}, {0, 0, -1}},
    {{1, 1, 0}, {0, 0, -1}}, {{0, 1, 0}, {0, 0, -1}},
    {{1, 0, 1}, {0, 0, 1}},  {{0, 0, 1}, {0, 0, 1}},
    {{0, 1, 1}, {0, 0, 1}},  {{1, 1, 1}, {0, 0, 1}},
    {{0, 0, 1}, {-1, 0, 0}}, {{0, 0, 0}, {-1, 0, 0}},
    {{0, 1, 0}, {-1, 0, 0}}, {{0, 1, 1}, {-1, 0, 0}},
    {{1, 0, 0}, {1, 0, 0}},  {{1, 0, 1}, {1, 0, 0}},
    {{1, 1, 1}, {1, 0, 0}},  {{1, 1, 0}, {1, 0, 0}},
    {{0, 1, 0}, {0, 1, 0}},  {{1, 1, 0}, {0, 1, 0}},
    {{1, 1, 1}, {0, 1, 0}},  {{0, 1, 1}, {0, 1, 0}},
    {{0, 0, 1}, {0, -1, 0}}, {{1, 0, 1}, {0, -1, 0}},
    {{1, 0, 0}, {0, -1, 0}}, {{0, 0, 0}, {0, -1, 0}},
};
inline constexpr uint16_t kUnitBoxIdx[] = {
    0, 1, 2, 0, 2, 3,   4, 5, 6, 4, 6, 7,
    8, 9, 10, 8, 10, 11, 12, 13, 14, 12, 14, 15,
    16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23};
static_assert(sizeof(BoxVertex) == 24, "box vertex stride");

// ADR 0021 slice 4 core: placement projection. Occupied
// cells become building instances at their true world
// position (district spiral cell * 512 m + local 8 m cell,
// 6 m footprint centred in the cell); reserved cells become
// low ghost instances (one floor) so queued builds read as
// construction. Deterministic order (district, z, x),
// truncated at max_instances (P3 budget); presentation only.
inline std::vector<Instance> make_placement_scene(
    const sim::PlacementGrid& grid, uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (int64_t d = 0; d < grid.district_count(); ++d) {
    const sim::GridCell cell = sim::spiral_cell(d);
    const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
    const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
    for (int64_t z = 0; z < sim::kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < sim::kPlacementCellsPerSide; ++x) {
        const bool occ = grid.occupied(d, x, z);
        const bool res = !occ && grid.reserved(d, x, z);
        if (!occ && !res) continue;
        if (out.size() >= max_instances) return out;
        const uint32_t h = hash32(
            static_cast<uint32_t>(d * 4096 + z * 64 + x) *
            2654435761u);
        Instance in{};
        // Slice 8j player prominence: occupied buildings
        // fill 7.2 m of the 8 m cell and stand 6..21 floors
        // (min 19.2 m, above the founding projection's
        // 2..5 floors / 16 m max), so what the player built
        // reads over aggregate projection houses in the
        // founding screenshots; ghosts stay 6 m / 1 floor.
        const float fp = occ ? 7.2f : 6.0f;
        const float inset = (8.0f - fp) * 0.5f;
        in.pos[0] = ox + static_cast<float>(x) * 8.0f + inset;
        in.pos[1] = 0.0f;
        in.pos[2] = oz + static_cast<float>(z) * 8.0f + inset;
        in.scale[0] = fp;
        in.scale[2] = fp;
        in.scale[1] = occ ? 3.2f * static_cast<float>(6 + h % 16)
                          : 3.2f;
        // Ghost sentinel (seed 7 is the ground tint).
        // Player buildings clear the backdrop bit and never
        // collide with reserved seeds 7..15 (ground/tree).
        uint32_t player_seed = h & ~kBackdropSeedBit &
                             ~kProjectionSeedBit;
        if (player_seed <= 15u) player_seed += 16u;
        in.seed = res ? 0xffffffffu : player_seed;
        out.push_back(in);
      }
  }
  return out;
}


// ADR 0023 slice 3a: road projection. Each paved cell is a
// flat full-cell asphalt slab (8x8 m, 0.3 m tall so it sits
// above the ground slab without z-fighting; full cell so
// adjacent cells read as one continuous street). Seed
// 0xfffffffd is the shader asphalt tint. Deterministic
// order (district, z, x), truncated at max_instances;
// presentation only, never mutates the grid.
inline constexpr uint32_t kRoadSeed = 0xfffffffd;
inline std::vector<Instance> make_road_scene(
    const sim::RoadGrid& roads, uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (int64_t d = 0; d < roads.district_count(); ++d) {
    const sim::GridCell cell = sim::spiral_cell(d);
    const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
    const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
    for (int64_t z = 0; z < sim::kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < sim::kPlacementCellsPerSide; ++x) {
        if (!roads.is_road(d, x, z)) continue;
        if (out.size() >= max_instances) return out;
        Instance in{};
        in.pos[0] = ox + static_cast<float>(x) * 8.0f;
        in.pos[1] = 0.0f;
        in.pos[2] = oz + static_cast<float>(z) * 8.0f;
        in.scale[0] = 8.0f;
        in.scale[1] = 0.3f;
        in.scale[2] = 8.0f;
        in.seed = kRoadSeed;
        out.push_back(in);
      }
  }
  return out;
}


// Slice 8y street trees (presentation only): every fourth
// road cell (x+z divisible by 4, so junctions count once)
// carries a small green canopy box at a hash-chosen cell
// corner, breaking the flat asphalt/tan founding frame with
// modern street greenery. Deterministic order (district,
// z, x), truncated at max_instances; never mutates roads,
// no sim/save/hash effect. Seed 14 is the shader tree tint.
inline constexpr uint32_t kTreeSeed = 14u;
inline std::vector<Instance> make_street_tree_scene(
    const sim::RoadGrid& roads, uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (int64_t d = 0; d < roads.district_count(); ++d) {
    const sim::GridCell cell = sim::spiral_cell(d);
    const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
    const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
    for (int64_t z = 0; z < sim::kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < sim::kPlacementCellsPerSide; ++x) {
        if (!roads.is_road(d, x, z) || (x + z) % 4 != 0)
          continue;
        if (out.size() >= max_instances) return out;
        const uint32_t h = hash32(static_cast<uint32_t>(
            d * 4096 + z * 64 + x) * 2654435761u ^ 0x7ee5u);
        Instance in{};
        const float cx = (h & 1u) ? 5.0f : 0.6f;
        const float cz = (h & 2u) ? 5.0f : 0.6f;
        in.pos[0] = ox + static_cast<float>(x) * 8.0f + cx;
        in.pos[1] = 0.0f;
        in.pos[2] = oz + static_cast<float>(z) * 8.0f + cz;
        in.scale[0] = 2.4f;
        in.scale[1] = (h & 4u) ? 6.4f : 4.8f;
        in.scale[2] = 2.4f;
        in.seed = kTreeSeed;
        out.push_back(in);
      }
  }
  return out;
}


// ADR 0025 option B slice 1: aggregate projection core.
// The founding district is aggregate state (homes/jobs)
// with a near-empty placement grid; the tapered/thinned
// backdrop screenshot (CI 53233910049) reads as an empty
// dark plot, so derive deterministic low houses from the
// aggregate counts on cells that are neither occupied,
// reserved nor road. Road-adjacent cells first (frontage
// reads as streets), then hash order. Count is
// (homes+jobs)/4 capped 320, minus real occupied+reserved
// cells, so projection shrinks as real placement grows.
// Slice 8r: projection seeds carry bit 30 plus the cell
// hash (was one flat sentinel colour: 259 identical warm
// houses on a tan plot read as one carpet in founding
// screenshots). Shader gives them varied muted warm
// facades; player seeds clear bits 31+30, backdrop sets
// bit 31, so the three classes never collide.
// Presentation only; no sim/save change, fail closed on
// hostile district/counts.
inline constexpr uint32_t kProjectionSeed = kProjectionSeedBit;
inline bool is_projection_seed(uint32_t seed) {
  return (seed & kBackdropSeedBit) == 0u &&
         (seed & kProjectionSeedBit) != 0u;
}
inline uint32_t projection_seed(uint32_t h) {
  return kProjectionSeedBit | (h & 0x3fffffffu);
}
// Slice 7u: density-tier projection height. The 7q probe
// measured 38.25 homes/cell at megacity scale, yet the
// projection drew founding-scale 2-5 floors at every
// size, so a million-resident city would read as a
// village. Floors tier by (homes+jobs) per placement
// cell [GT]: <1 founding 2-5 (unchanged), 1-4: 4-9,
// 4-16: 8-17, 16-64: 16-31, >=64: 24-43. Pure hash
// spread inside the tier; hostile counts clamp low.
inline int64_t projection_floors(uint32_t h, int64_t homes,
                                 int64_t jobs) {
  __int128 units = homes > 0 ? homes : 0;
  units += jobs > 0 ? jobs : 0;
  const int64_t cells = sim::kPlacementCellsPerSide *
                        sim::kPlacementCellsPerSide;
  // Slice 8bd skyline variance: founding tier keeps the
  // 2-5 floor base but ~4% of houses (hash slice) rise to
  // 7-9 floor landmarks, so the projected town has a
  // skyline step instead of one uniform roof plane
  // (8bc verdict: still flat carpet after shadows).
  if (units < cells) {
    if ((h >> 16) % 100u >= 37u && (h >> 16) % 100u < 41u)
      return 7 + static_cast<int64_t>((h >> 8) % 3u);
    return 2 + h % 4;
  }
  if (units < 4 * cells) return 4 + h % 6;
  if (units < 16 * cells) return 8 + h % 10;
  if (units < 64 * cells) return 16 + h % 16;
  return 24 + h % 20;
}
inline std::vector<Instance> make_aggregate_projection(
    const sim::PlacementGrid& grid, const sim::RoadGrid& roads,
    int64_t district, int64_t homes, int64_t jobs,
    uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0 || district < 0 ||
      district >= grid.district_count() ||
      district >= roads.district_count() || homes < 0 ||
      jobs < 0)
    return out;
  int64_t want = (homes + jobs) / 4;
  if (want > 320) want = 320;
  want -= grid.occupied_count(district) +
          grid.reserved_count(district);
  if (want <= 0) return out;
  if (want > static_cast<int64_t>(max_instances))
    want = static_cast<int64_t>(max_instances);
  struct Cand { uint32_t score; int64_t x, z; };
  std::vector<Cand> cands;
  for (int64_t z = 0; z < sim::kPlacementCellsPerSide; ++z)
    for (int64_t x = 0; x < sim::kPlacementCellsPerSide; ++x) {
      if (grid.occupied(district, x, z) ||
          grid.reserved(district, x, z) ||
          roads.is_road(district, x, z))
        continue;
      const bool frontage =
          roads.is_road(district, x - 1, z) ||
          roads.is_road(district, x + 1, z) ||
          roads.is_road(district, x, z - 1) ||
          roads.is_road(district, x, z + 1);
      const uint32_t h = hash32(static_cast<uint32_t>(
          district * 4096 + z * 64 + x) * 2654435761u ^
          0x51ab3u);
      cands.push_back({(frontage ? 0u : 0x80000000u) |
                           (h >> 1),
                       x, z});
    }
  std::sort(cands.begin(), cands.end(),
            [](const Cand& a, const Cand& b) {
              return a.score < b.score;
            });
  if (static_cast<int64_t>(cands.size()) > want)
    cands.resize(static_cast<size_t>(want));
  std::sort(cands.begin(), cands.end(),
            [](const Cand& a, const Cand& b) {
              return a.z != b.z ? a.z < b.z : a.x < b.x;
            });
  const sim::GridCell cell = sim::spiral_cell(district);
  const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
  const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
  for (const Cand& c : cands) {
    const uint32_t h = hash32(static_cast<uint32_t>(
        district * 4096 + c.z * 64 + c.x) * 2654435761u);
    Instance in{};
    // Footprint 6.2..7.0 m by hash (8j 6.8 m base, 8s
    // variation breaks the uniform carpet; still narrower
    // than player buildings at 7.2 m), centred in cell.
    const float fp = 6.2f + static_cast<float>(h % 5u) * 0.2f;
    const float inset = (8.0f - fp) * 0.5f;
    in.pos[0] = ox + static_cast<float>(c.x) * 8.0f + inset;
    in.pos[1] = 0.0f;
    in.pos[2] = oz + static_cast<float>(c.z) * 8.0f + inset;
    in.scale[0] = fp;
    in.scale[2] = fp;
    in.scale[1] = 3.2f * static_cast<float>(
        projection_floors(h, homes, jobs));
    in.seed = projection_seed(h);
    out.push_back(in);
  }
  return out;
}


// ADR 0023 slice 3b core: road drag preview. Segment
// cells as flat slabs raised 0.6 m so they read above
// paved asphalt; amber ghost seed when the segment can
// pave (quote ok), red when blocked by a building or
// reservation. Hostile endpoints / unknown district ->
// empty (fail closed). Presentation only.
inline std::vector<Instance> make_road_preview_scene(
    const sim::RoadGrid& roads,
    const sim::PlacementGrid& buildings, int64_t district,
    int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
  std::vector<Instance> out;
  if (district < 0 || district >= roads.district_count())
    return out;
  const auto cells =
      sim::RoadGrid::segment_cells(x0, z0, x1, z1);
  if (cells.empty()) return out;
  const bool valid = roads
      .quote_segment(buildings, district, x0, z0, x1, z1)
      .has_value();
  const sim::GridCell cell = sim::spiral_cell(district);
  const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
  const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
  for (const auto& [x, z] : cells) {
    Instance in{};
    in.pos[0] = ox + static_cast<float>(x) * 8.0f;
    in.pos[1] = 0.0f;
    in.pos[2] = oz + static_cast<float>(z) * 8.0f;
    in.scale[0] = 8.0f;
    in.scale[1] = 0.6f;
    in.scale[2] = 8.0f;
    in.seed = valid ? 0xffffffffu : 0xfffffffeu;
    out.push_back(in);
  }
  return out;
}

// ADR 0021 slice 4b core: merge placement instances into
// the decorative city within the same instance budget:
// placement instances replace decorative ones from the tail
// (ground slab is decorative[0] in the renderer and is
// never replaced when budget >= 1 + placement count is
// honoured by the caller reserving slot 0). Placement
// larger than the scene truncates to the scene size.
inline std::vector<Instance> overlay_placement(
    std::vector<Instance> scene,
    const std::vector<Instance>& placement) {
  const size_t n = placement.size() < scene.size()
                       ? placement.size()
                       : scene.size();
  for (size_t i = 0; i < n; ++i)
    scene[scene.size() - n + i] = placement[i];
  return scene;
}

// Tap preview ghost (ADR 0021): footprint rect at the
// tapped cell, 2 floors so it reads above queued ghosts
// (1 floor). Valid placement = amber ghost seed; blocked
// (occupied/reserved/edge) = red seed 0xfffffffe, cells
// clipped to the district so the overhang is visible as
// missing. Unknown tool / district -> empty (fail
// closed). Presentation only, never mutates the grid.
inline std::vector<Instance> make_preview_scene(
    const sim::PlacementGrid& grid, int64_t district,
    int64_t cell_x, int64_t cell_z, uint32_t tool_id) {
  std::vector<Instance> out;
  const auto fp = sim::footprint_for_tool_id(tool_id);
  if (!fp || district < 0 ||
      district >= grid.district_count())
    return out;
  const bool valid = sim::can_place_tool(
      grid, district, cell_x, cell_z, tool_id);
  const sim::GridCell cell = sim::spiral_cell(district);
  const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
  const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
  for (int64_t dz = 0; dz < fp->depth; ++dz)
    for (int64_t dx = 0; dx < fp->width; ++dx) {
      const int64_t x = cell_x + dx, z = cell_z + dz;
      if (x < 0 || z < 0 ||
          x >= sim::kPlacementCellsPerSide ||
          z >= sim::kPlacementCellsPerSide)
        continue;
      Instance in{};
      in.pos[0] = ox + static_cast<float>(x) * 8.0f + 0.4f;
      in.pos[1] = 0.0f;
      in.pos[2] = oz + static_cast<float>(z) * 8.0f + 0.4f;
      in.scale[0] = 7.2f;  // matches built footprint (8j)
      in.scale[1] = 6.4f;
      in.scale[2] = 7.2f;
      in.seed = valid ? 0xffffffffu : 0xfffffffeu;
      out.push_back(in);
    }
  return out;
}

// Slice 8ba building drop shadows (presentation only):
// flat dark slabs offset away from the sun (sun_dir
// 0.4,0.8,0.3 in the renderer, so shadows fall -x/-z,
// length ~0.12*height capped 2 m) under every standing
// building instance, so projected/player houses sit on
// the plot instead of merging into one carpet tone at
// attract pitch. Seed 16 is the shadow tint; roads
// (0.3 m), trees (seed 14), ghosts/sentinels and ground
// seeds are skipped. Deterministic, capped, never sim.
inline constexpr uint32_t kShadowSeed = 16u;
inline std::vector<Instance> make_building_shadows(
    const std::vector<Instance>& buildings,
    uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (const Instance& b : buildings) {
    if (out.size() >= max_instances) break;
    if (b.scale[1] <= 3.0f || b.seed <= 22u ||
        b.seed >= 0xffffff00u ||
        (b.seed & kBackdropSeedBit) != 0u)
      continue;
    float len = b.scale[1] * 0.12f;
    if (len > 2.0f) len = 2.0f;
    Instance sh{};
    sh.pos[0] = b.pos[0] - len;
    sh.pos[1] = 0.0f;
    sh.pos[2] = b.pos[2] - len * 0.75f;
    sh.scale[0] = b.scale[0];
    sh.scale[1] = 0.28f;  // above plot tiles (0.2), below roads
    sh.scale[2] = b.scale[2];
    sh.seed = kShadowSeed;
    out.push_back(sh);
  }
  return out;
}

// Slice 8be rooftop details (presentation only): a small
// plant-room / water-tank box on ~60% of standing
// buildings at least 4 floors tall, hash-placed inside
// the roof, so roofs read as modern city blocks from the
// attract pitch instead of bare slabs. Seed 17 is the
// rooftop tint; backdrop/ground/tree/shadow/ghost/road
// seeds are skipped. Deterministic, capped, never sim.
inline constexpr uint32_t kRooftopSeed = 17u;
inline std::vector<Instance> make_rooftop_details(
    const std::vector<Instance>& buildings,
    uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (const Instance& b : buildings) {
    if (out.size() >= max_instances) break;
    if (b.scale[1] < 12.8f || b.scale[0] < 5.0f ||
        b.scale[2] < 5.0f || b.seed <= 22u ||
        b.seed >= 0xffffff00u ||
        (b.seed & kBackdropSeedBit) != 0u)
      continue;
    const uint32_t h = hash32(
        static_cast<uint32_t>(b.pos[0] * 8.0f + 4096.0f) *
            2654435761u ^
        static_cast<uint32_t>(b.pos[2] * 8.0f + 4096.0f) *
            2246822519u);
    if (h % 100u >= 60u) continue;
    Instance r{};
    const float w = 1.4f + static_cast<float>(h % 3u) * 0.4f;
    r.pos[0] = b.pos[0] + 0.8f +
        static_cast<float>((h >> 8) % 100u) / 100.0f *
            (b.scale[0] - w - 1.6f);
    r.pos[1] = b.scale[1];
    r.pos[2] = b.pos[2] + 0.8f +
        static_cast<float>((h >> 16) % 100u) / 100.0f *
            (b.scale[2] - w - 1.6f);
    r.scale[0] = w;
    r.scale[1] = 1.2f;
    r.scale[2] = w;
    r.seed = kRooftopSeed;
    out.push_back(r);
  }
  return out;
}

// Slice 8bh street lamps (presentation only): every
// eighth road cell (x+z divisible by 8, offset from the
// tree pattern) carries a slim modern lamp post at the
// cell corner opposite the trees, so streets read as lit
// modern avenues at attract pitch. Seed 18 is the lamp
// tint. Deterministic order (district, z, x), capped,
// never mutates roads, no sim/save/hash effect.
inline constexpr uint32_t kLampSeed = 18u;
inline std::vector<Instance> make_street_lamp_scene(
    const sim::RoadGrid& roads, uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (int64_t d = 0; d < roads.district_count(); ++d) {
    const sim::GridCell cell = sim::spiral_cell(d);
    const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
    const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
    for (int64_t z = 0; z < sim::kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < sim::kPlacementCellsPerSide; ++x) {
        if (!roads.is_road(d, x, z) || (x + z) % 8 != 4)
          continue;
        if (out.size() >= max_instances) return out;
        Instance in{};
        in.pos[0] = ox + static_cast<float>(x) * 8.0f + 0.4f;
        in.pos[1] = 0.0f;
        in.pos[2] = oz + static_cast<float>(z) * 8.0f + 7.2f;
        in.scale[0] = 0.4f;
        in.scale[1] = 5.6f;
        in.scale[2] = 0.4f;
        in.seed = kLampSeed;
        out.push_back(in);
      }
  }
  return out;
}

// Slice 8bj parked cars (presentation only): every sixth
// road cell (x+z divisible by 6, offset from trees/lamps)
// carries a low modern car box in one of four muted
// colours (seeds 19..22), orientation hash-chosen, so
// streets read as lived-in modern avenues instead of
// empty asphalt at attract pitch. Deterministic order
// (district, z, x), capped, never mutates roads, no
// sim/save/hash effect.
inline constexpr uint32_t kCarSeedBase = 19u;
inline std::vector<Instance> make_parked_car_scene(
    const sim::RoadGrid& roads, uint32_t max_instances) {
  std::vector<Instance> out;
  if (max_instances == 0) return out;
  out.reserve(max_instances);
  for (int64_t d = 0; d < roads.district_count(); ++d) {
    const sim::GridCell cell = sim::spiral_cell(d);
    const float ox = static_cast<float>(cell.x) * 512.0f - 256.0f;
    const float oz = static_cast<float>(cell.y) * 512.0f - 256.0f;
    for (int64_t z = 0; z < sim::kPlacementCellsPerSide; ++z)
      for (int64_t x = 0; x < sim::kPlacementCellsPerSide; ++x) {
        if (!roads.is_road(d, x, z) || (x + z) % 6 != 2)
          continue;
        if (out.size() >= max_instances) return out;
        const uint32_t h = hash32(static_cast<uint32_t>(
            d * 4096 + z * 64 + x) * 2246822519u ^ 0xca75u);
        Instance in{};
        const bool along_x = (h & 4u) != 0u;
        in.pos[0] = ox + static_cast<float>(x) * 8.0f +
                    (along_x ? 1.9f : 3.05f);
        in.pos[1] = 0.3f;  // on the road slab
        in.pos[2] = oz + static_cast<float>(z) * 8.0f +
                    (along_x ? 3.05f : 1.9f);
        in.scale[0] = along_x ? 4.2f : 1.9f;
        in.scale[1] = 1.5f;
        in.scale[2] = along_x ? 1.9f : 4.2f;
        in.seed = kCarSeedBase + (h % 4u);
        out.push_back(in);
      }
  }
  return out;
}

inline uint64_t scene_checksum(const std::vector<Instance>& v) {
  uint64_t h = 1469598103934665603ull;
  for (const Instance& in : v) {
    h ^= in.seed;
    h *= 1099511628211ull;
    h ^= static_cast<uint32_t>(in.scale[1] * 64.0f);
    h *= 1099511628211ull;
  }
  return h;
}

}  // namespace astivale::render
