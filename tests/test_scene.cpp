// P3 scene generation: deterministic, bounded, right size.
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
    if (in.scale[0] < 12.0f || in.scale[0] > 18.0f) return 5;
  }
  std::printf("scene ok checksum=%016llx bytes=%zu\n",
              static_cast<unsigned long long>(scene_checksum(a)),
              a.size() * sizeof(Instance));
  return 0;
}
