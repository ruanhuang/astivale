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
    if (in.scale[1] < 2.0f || in.scale[1] > 95.0f) return 4;
    if (in.scale[0] < 10.0f || in.scale[0] > 15.0f) return 5;
    if (in.scale[2] < 10.0f || in.scale[2] > 15.0f) return 6;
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
  std::printf("scene ok checksum=%016llx bytes=%zu\n",
              static_cast<unsigned long long>(scene_checksum(a)),
              a.size() * sizeof(Instance));
  return 0;
}
