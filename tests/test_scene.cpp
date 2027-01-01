// P3 scene generation: deterministic, bounded, right size.
#include <cmath>
#include <cstdio>

#include "astivale/render/camera.hpp"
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

  // ADR 0019 slice 1 camera core.
  {
    Camera c;
    float e0[3]; c.eye(e0, 150.0f);
    float d = std::sqrt((e0[0]-c.target_x)*(e0[0]-c.target_x) +
                        (e0[1]-150.0f)*(e0[1]-150.0f) +
                        (e0[2]-c.target_z)*(e0[2]-c.target_z));
    if (std::fabs(d - c.distance) > 1.0f) return 20;
    // Grab-world pan: drag right at yaw 0 moves target -x,
    // scaled by distance; drag down moves target -z (forward).
    Camera p; p.yaw = 0.0f;
    if (!p.pan(0.5f, 0.0f)) return 21;
    if (std::fabs(p.target_x + 0.5f * p.distance * 1.6f) > 1.0f)
      return 22;
    if (std::fabs(p.target_z) > 0.01f) return 23;
    Camera q; q.yaw = 0.0f;
    if (!q.pan(0.0f, 0.25f)) return 24;
    if (std::fabs(q.target_z + 0.25f * q.distance * 1.6f) > 1.0f)
      return 25;
    // Target clamp radius.
    Camera r; r.yaw = 0.0f;
    for (int i = 0; i < 50; ++i) r.pan(-1.0f, -1.0f);
    float rr = std::sqrt(r.target_x*r.target_x +
                         r.target_z*r.target_z);
    if (rr > Camera::kMaxTargetRadius + 0.1f) return 26;
    // Zoom clamps both ends; pinch-in factor<1 zooms out.
    Camera z;
    if (!z.zoom(100.0f) || z.distance != Camera::kMinDistance)
      return 27;
    if (!z.zoom(0.001f) || z.distance != Camera::kMaxDistance)
      return 28;
    // Yaw wraps; pitch clamps.
    Camera w; w.yaw = 3.0f;
    if (!w.rotate(1.0f) || w.yaw > 3.1416f || w.yaw < -3.1416f)
      return 29;
    if (!w.tilt(10.0f) || w.pitch != Camera::kMaxPitch) return 30;
    if (!w.tilt(-10.0f) || w.pitch != Camera::kMinPitch) return 31;
    // Hostile input: no mutation, returns false.
    Camera h; const Camera before = h;
    const float nan = std::nan("");
    if (h.pan(nan, 0.0f) || h.zoom(0.0f) || h.zoom(-2.0f) ||
        h.rotate(nan) || h.tilt(nan) || h.zoom(nan)) return 32;
    if (h.target_x != before.target_x || h.yaw != before.yaw ||
        h.pitch != before.pitch || h.distance != before.distance)
      return 33;
    h.pan(0.5f, 0.5f); h.reset();
    if (h.target_x != 0.0f || h.distance != Camera{}.distance)
      return 34;

    // View-projection: target at NDC centre, above = up
    // (negative NDC y, Vulkan flip), behind eye w < 0.
    float vp[16];
    camera_view_proj(c, 16.0f/9.0f, 150.0f, vp);
    auto project = [&](float x, float y, float z, float o[4]) {
      const float v[4] = {x, y, z, 1.0f};
      for (int row = 0; row < 4; ++row) {
        o[row] = 0;
        for (int col = 0; col < 4; ++col) o[row] += vp[col*4+row]*v[col];
      }
    };
    float o[4];
    project(c.target_x, 150.0f, c.target_z, o);
    if (o[3] <= 0 || std::fabs(o[0]/o[3]) > 0.001f ||
        std::fabs(o[1]/o[3]) > 0.001f) return 35;
    project(c.target_x, 750.0f, c.target_z, o);
    if (o[1]/o[3] > -0.1f) return 36;
    float eye[3]; c.eye(eye, 150.0f);
    project(eye[0]*2 - c.target_x, 150.0f, eye[2]*2 - c.target_z, o);
    if (o[3] >= 0) return 37;

    // Ground picking: centre tap hits ground beyond the
    // raised target along view direction; left/right taps
    // land symmetric around centre hit; sky tap (top of
    // screen at low pitch) and NaN fail closed.
    auto centre = camera_ground_point(c, 16.0f/9.0f, 150.0f, 0, 0);
    if (!centre) return 38;
    auto left = camera_ground_point(c, 16.0f/9.0f, 150.0f, -0.5f, 0);
    auto right = camera_ground_point(c, 16.0f/9.0f, 150.0f, 0.5f, 0);
    if (!left || !right) return 39;
    float mid_x = (left->first + right->first) * 0.5f;
    float mid_z = (left->second + right->second) * 0.5f;
    if (std::fabs(mid_x - centre->first) > 1.0f ||
        std::fabs(mid_z - centre->second) > 1.0f) return 40;
    Camera low; low.pitch = Camera::kMinPitch;
    if (camera_ground_point(low, 16.0f/9.0f, 150.0f, 0, -1.0f))
      return 41;
    if (camera_ground_point(c, 16.0f/9.0f, 150.0f,
                            std::nan(""), 0)) return 42;
    // Round-trip: projecting the centre ground hit returns
    // NDC ~0 (picking and rendering agree).
    project(centre->first, 0.0f, centre->second, o);
    if (o[3] <= 0 || std::fabs(o[0]/o[3]) > 0.001f ||
        std::fabs(o[1]/o[3]) > 0.001f) return 43;
    // Inertia: fling pans, decays to a stop in bounded
    // steps, hostile velocity/dt fail closed.
    {
      Camera ic; CameraInertia in;
      in.fling(1.0f, 0.0f);
      float prev_x = ic.target_x, prev_z = ic.target_z;
      int steps = 0;
      while (in.step(ic, 1.0f / 60.0f) && steps < 600) ++steps;
      if (steps >= 600 || in.moving()) return 44;
      if (ic.target_x == prev_x && ic.target_z == prev_z)
        return 45;
      in.fling(std::nan(""), 0.0f);
      if (in.moving()) return 46;
      in.fling(1.0f, 0.0f);
      if (in.step(ic, std::nan("")) || in.moving()) return 47;
      in.fling(100.0f, 0.0f);
      if (in.vx > 3.0f) return 48;
    }
    std::printf("camera ok eye=%.0f,%.0f,%.0f\n", e0[0], e0[1], e0[2]);
  }
  std::printf("scene ok checksum=%016llx bytes=%zu\n",
              static_cast<unsigned long long>(scene_checksum(a)),
              a.size() * sizeof(Instance));
  return 0;
}
