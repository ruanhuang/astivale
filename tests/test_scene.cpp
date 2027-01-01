// P3 scene generation: deterministic, bounded, right size.
#include <cmath>
#include <cstdio>

#include "astivale/render/scene.hpp"

int main() {
  using namespace astivale::render;
  auto a = make_city_scene(20000, 42);
  auto b = make_city_scene(20000, 42);
  if (a.size() != 20000) return 1;
  if (scene_checksum(a) != scene_checksum(b)) return 2;
  if (scene_checksum(make_city_scene(20000, 43)) == scene_checksum(a))
    return 3;
  for (const Instance& in : a) {
    if (in.scale[1] < 2.0f || in.scale[1] > 660.0f) return 4;  // x2.2 presentation heights
    if (in.scale[0] < 10.0f || in.scale[0] > 21.0f) return 5;
    if (in.scale[2] < 10.0f || in.scale[2] > 21.0f) return 6;
    // Heights quantise to 3.2 m floors.
    float floors = in.scale[1] / 3.2f;
    if (std::fabs(floors - std::round(floors)) > 0.01f) return 7;
  }
  // Avenue gap: x step across a block boundary (gx 7 -> 8)
  // exceeds the normal 22 m pitch by the 16 m avenue.
  if (std::fabs((a[8].pos[0] - a[7].pos[0]) - 38.0f) > 0.01f) return 8;
  if (std::fabs((a[7].pos[0] - a[6].pos[0]) - 22.0f) > 0.01f) return 9;
  // Odd counts stay exact and centred (mean x within one pitch).
  for (uint32_t n : {1u, 11999u, 12000u}) {
    auto v = make_city_scene(n, 42);
    if (v.size() != n) return 10;
    double mean_x = 0;
    for (const Instance& in : v) mean_x += in.pos[0];
    mean_x /= n;
    if (std::fabs(mean_x) > 22.0) return 11;
  }
  if (!make_city_scene(0, 42).empty()) return 12;
  // Skyline profile: downtown towers exist and the centre is
  // much taller than the edge (presentation exaggeration).
  {
    float max_h = 0, centre_sum = 0, edge_sum = 0;
    int centre_n = 0, edge_n = 0;
    for (const Instance& in : a) {
      if (in.scale[1] > max_h) max_h = in.scale[1];
      float r2 = in.pos[0] * in.pos[0] + in.pos[2] * in.pos[2];
      if (r2 < 300.0f * 300.0f) { centre_sum += in.scale[1]; ++centre_n; }
      if (r2 > 1500.0f * 1500.0f) { edge_sum += in.scale[1]; ++edge_n; }
    }
    if (max_h < 450.0f) return 13;  // downtown towers read at orbit distance
    if (centre_n == 0 || edge_n == 0) return 14;
    if (centre_sum / centre_n < 2.5f * (edge_sum / edge_n))
      return 15;
    std::printf("scene skyline max=%.1f centre=%.1f edge=%.1f\n",
                max_h, centre_sum / centre_n, edge_sum / edge_n);
  }
  // Square-ish extents at the shell count (12k): x/z spans
  // within 25% so the city does not read as a slab.
  {
    auto v = make_city_scene(12000, 42);
    float min_x = 1e9f, max_x = -1e9f, min_z = 1e9f, max_z = -1e9f;
    for (const Instance& in : v) {
      if (in.pos[0] < min_x) min_x = in.pos[0];
      if (in.pos[0] > max_x) max_x = in.pos[0];
      if (in.pos[2] < min_z) min_z = in.pos[2];
      if (in.pos[2] > max_z) max_z = in.pos[2];
    }
    float sx = max_x - min_x, sz = max_z - min_z;
    if (sx < 0.75f * sz || sz < 0.75f * sx) return 16;
    std::printf("scene extents x=%.0f z=%.0f\n", sx, sz);
  }
  std::printf("scene ok checksum=%016llx bytes=%zu\n",
              static_cast<unsigned long long>(scene_checksum(a)),
              a.size() * sizeof(Instance));
  return 0;
}
