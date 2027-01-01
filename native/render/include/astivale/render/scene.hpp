#pragma once
// Phase 0 P3: deterministic instanced-city scene generation.
// Presentation-only data (floats allowed here, never in sim). Same
// seed + count always yields the same instances on any device, so
// device soak runs are comparable.
#include <cstdint>
#include <vector>

namespace astivale::render {

struct Instance {
  float pos[3];    // world metres, base corner
  float scale[3];  // world metres
  uint32_t seed;   // colour seed for the shader palette
};
static_assert(sizeof(Instance) == 28, "instance stride must match shader");

inline uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}

// Grid city centred on origin, 24 m pitch. Heights fall off from the
// centre so the skyline reads as a city, not a noise field.
inline std::vector<Instance> make_city_scene(uint32_t count, uint32_t seed) {
  std::vector<Instance> out;
  out.reserve(count);
  const uint32_t cols = 160;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t gx = i % cols;
    const uint32_t gz = i / cols;
    const uint32_t h = hash32(seed + i * 2654435761u);
    const float cx = (static_cast<float>(gx) - 80.0f) / 80.0f;
    const float cz = (static_cast<float>(gz) - 62.0f) / 62.0f;
    const float centre = 1.0f - (cx * cx + cz * cz) * 0.5f;
    const float height =
        (8.0f + static_cast<float>(h % 1000) / 1000.0f * 82.0f) *
        (centre > 0.25f ? centre : 0.25f);
    Instance in;
    in.pos[0] = (static_cast<float>(gx) - 80.0f) * 24.0f;
    in.pos[1] = 0.0f;
    in.pos[2] = (static_cast<float>(gz) - 62.0f) * 24.0f;
    in.scale[0] = 12.0f + static_cast<float>((h >> 8) % 7);
    in.scale[1] = height;
    in.scale[2] = 12.0f + static_cast<float>((h >> 16) % 7);
    in.seed = h;
    out.push_back(in);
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
