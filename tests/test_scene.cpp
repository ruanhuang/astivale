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
    if (in.seed == 7u || in.seed == 8u || in.seed == 9u ||
        in.seed == 10u || in.seed == 11u ||
        in.seed == 12u || in.seed == 13u ||
        in.seed == 15u) {
      // Ground tile: backdrop (7/10) or founding plot (8).
      if (in.scale[1] != 0.2f) return 4;
      continue;
    }
    // Standing backdrop carries the desaturation flag.
    if ((in.seed & kBackdropSeedBit) == 0u) return 120;
    if (in.scale[1] < 2.0f || in.scale[1] > 660.0f) return 4;  // x2.2 presentation heights
    // Footprint 8.4-21 m: low backdrop shrinks to 60%.
    if (in.scale[0] < 8.0f || in.scale[0] > 21.0f) return 5;
    if (in.scale[2] < 8.0f || in.scale[2] > 21.0f) return 6;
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
  // Streak investigation lock (2027-01-02): every instance
  // is finite, positively scaled, inside the grid extent,
  // and never carries the reserved ground seed 7 -- so the
  // left-edge streaks are not a degenerate/off-grid/ground
  // instance in the scene data (winding already locked
  // below; vertex-input stride/offsets audited in renderer).
  for (const Instance& in : a) {
    for (int k = 0; k < 3; ++k) {
      if (!std::isfinite(in.pos[k]) || !std::isfinite(in.scale[k]))
        return 40;
      if (in.scale[k] <= 0.0f) return 41;
    }
    if (in.pos[1] != 0.0f) return 42;
    if (std::fabs(in.pos[0]) > 2000.0f ||
        std::fabs(in.pos[2]) > 2000.0f)
      return 43;
    if ((in.seed == 7u || in.seed == 8u || in.seed == 9u ||
         in.seed == 10u || in.seed == 11u ||
        in.seed == 12u || in.seed == 13u ||
         in.seed == 15u) &&
        in.scale[1] != 0.2f) return 44;
    // Ground seed only as a flat tile (clearing or thinned
    // backdrop); never a standing building.
  }
  // Skyline profile: downtown towers exist and the centre is
  // much taller than the edge (presentation exaggeration).
  {
    float max_h = 0, centre_sum = 0, edge_sum = 0;
    int centre_n = 0, edge_n = 0;
    for (const Instance& in : a) {
      if (in.scale[1] > max_h) max_h = in.scale[1];
      float r2 = in.pos[0] * in.pos[0] + in.pos[2] * in.pos[2];
      // Ring just outside the playable clearing (the
      // centre itself is flat ground now).
      if (r2 > 400.0f * 400.0f && r2 < 800.0f * 800.0f) {
        centre_sum += in.scale[1]; ++centre_n;
      }
      if (r2 > 1500.0f * 1500.0f) { edge_sum += in.scale[1]; ++edge_n; }
    }
    if (max_h < 180.0f) return 13;  // tapered skyline still reads at orbit distance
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
    // Playable clearing at shell count: many flat tiles,
    // no tall decorative instance inside +-288 m.
    int cleared = 0;
    for (const Instance& in : v) {
      const float ccx = in.pos[0] + in.scale[0] * 0.5f;
      const float ccz = in.pos[2] + in.scale[2] * 0.5f;
      const bool inside = ccx > -288.0f && ccx < 288.0f &&
                          ccz > -288.0f && ccz < 288.0f;
      const bool inside_d1 = ccx > 224.0f && ccx < 800.0f &&
                             ccz > -288.0f && ccz < 288.0f;
      if ((inside || inside_d1) && in.scale[1] > 1.0f)
        return 17;
      // Founding plot tint inside, backdrop ground outside:
      // the district boundary must be visible (ADR 0025).
      // District 1 has its own tint (seed 9) outside the
      // founding overlap.
      // 8u border ring / 8v checker: margin-only tiles
      // seed 12, playable interior 8/13 founding or 9.
      const bool playable =
          (ccx >= -256.0f && ccx <= 256.0f &&
           ccz >= -256.0f && ccz <= 256.0f) ||
          (ccx >= 256.0f && ccx <= 768.0f &&
           ccz >= -256.0f && ccz <= 256.0f);
      if ((inside || inside_d1) && !playable &&
          in.seed != 12u) return 112;
      if (playable && in.seed != 8u && in.seed != 9u &&
          in.seed != 13u && in.seed != 15u) return 116;
      if (!inside && !inside_d1 && in.scale[1] <= 1.0f &&
          in.seed != 7u && in.seed != 10u &&
          in.seed != 11u)
        return 113;
      if (inside) ++cleared;
    }
    if (cleared < 100) return 18;
    std::printf("scene clearing tiles=%d\n", cleared);
    // Two-tone superblock ground: both backdrop tints
    // appear in quantity outside the plots.
    int tone7 = 0, tone10 = 0, avenue11 = 0;
    for (const Instance& in : v) {
      if (in.seed == 7u) ++tone7;
      if (in.seed == 10u) ++tone10;
      if (in.seed == 11u) ++avenue11;
    }
    if (tone7 < 200 || tone10 < 200) return 121;
    // Avenue-edge ground draws the avenue grid lines.
    if (avenue11 < 200) return 122;
    std::printf("scene ground tones 7=%d 10=%d avenue=%d\n",
                tone7, tone10, avenue11);
    int border12 = 0, checker13 = 0, founding8 = 0;
    int checker15 = 0;
    for (const Instance& in : v) {
      if (in.seed == 12u) ++border12;
      if (in.seed == 13u) ++checker13;
      if (in.seed == 15u) ++checker15;
      if (in.seed == 8u) ++founding8;
    }
    if (border12 < 20 || checker13 < 20 || founding8 < 20 ||
        checker15 < 20)
      return 125;
    std::printf("scene plot border=%d checker=%d/%d founding=%d\n",
                border12, checker13, checker15, founding8);
    // Backdrop taper: nothing tall beside the clearing;
    // height allowance grows with distance from its edge.
    for (const Instance& in : v) {
      const float ccx = in.pos[0] + in.scale[0] * 0.5f;
      const float ccz = in.pos[2] + in.scale[2] * 0.5f;
      const float r = std::sqrt(ccx * ccx + ccz * ccz);
      if (r <= 512.0f && in.scale[1] > 112.0f) return 19;
      if (r <= 800.0f && in.scale[1] > 224.0f) return 19;
    }
    // Backdrop thinning: outside the clearing only a
    // minority of instances stand, so ground/streets read
    // between blocks instead of one roof carpet.
    int outside = 0, standing = 0;
    for (const Instance& in : v) {
      const float ccx = in.pos[0] + in.scale[0] * 0.5f;
      const float ccz = in.pos[2] + in.scale[2] * 0.5f;
      if (ccz > -288.0f && ccz < 288.0f &&
          ((ccx > -288.0f && ccx < 288.0f) ||
           (ccx > 224.0f && ccx < 800.0f)))
        continue;
      ++outside;
      if (in.scale[1] > 1.0f) ++standing;
    }
    if (outside == 0 || standing * 100 < outside * 30 ||
        standing * 100 > outside * 60)
      return 45;
    std::printf("scene backdrop standing=%d/%d\n", standing,
                outside);
    // Distance-graded thinning: the near ring beside the
    // plots stands sparsely (foreground carpet fix), the
    // far backdrop keeps its skyline density.
    int near_n = 0, near_stand = 0, far_n = 0, far_stand = 0;
    for (const Instance& in : v) {
      const float ccx = in.pos[0] + in.scale[0] * 0.5f;
      const float ccz = in.pos[2] + in.scale[2] * 0.5f;
      if (ccz > -288.0f && ccz < 288.0f &&
          ((ccx > -288.0f && ccx < 288.0f) ||
           (ccx > 224.0f && ccx < 800.0f)))
        continue;
      const float d0 = std::sqrt(ccx * ccx + ccz * ccz);
      const float dx1 = ccx - 512.0f;
      const float d1 = std::sqrt(dx1 * dx1 + ccz * ccz);
      const float r = d0 < d1 ? d0 : d1;
      if (r <= 550.0f) {
        ++near_n;
        if (in.scale[1] > 1.0f) ++near_stand;
      } else if (r > 950.0f) {
        ++far_n;
        if (in.scale[1] > 1.0f) ++far_stand;
      }
    }
    if (near_n == 0 || near_stand * 100 > near_n * 18)
      return 123;
    if (far_n == 0 || far_stand * 100 < far_n * 25)
      return 124;
    std::printf("scene near standing=%d/%d far=%d/%d\n",
                near_stand, near_n, far_stand, far_n);
    // Surviving low backdrop footprints are shrunk (60% of
    // 14-19 m = 8.4-11.4 m) so ground separates blocks;
    // towers keep their widened footprint.
    for (const Instance& in : v) {
      const float ccx = in.pos[0] + in.scale[0] * 0.5f;
      const float ccz = in.pos[2] + in.scale[2] * 0.5f;
      if (ccz > -288.0f && ccz < 288.0f &&
          ((ccx > -288.0f && ccx < 288.0f) ||
           (ccx > 224.0f && ccx < 800.0f)))
        continue;
      if (in.scale[1] > 1.0f && in.scale[1] <= 120.0f &&
          (in.scale[0] > 11.5f || in.scale[2] > 11.5f))
        return 115;
    }
  }

  // Dynamic clearing: district 2 (spiral cell (1,1),
  // centre 512,512) clears only when its id is live;
  // empty/hostile id lists fail safe (no plot tints).
  {
    auto v = make_city_scene(12000, 42, {0, 1, 2});
    int d2_tiles = 0;
    for (const Instance& in : v) {
      const float ccx = in.pos[0] + in.scale[0] * 0.5f;
      const float ccz = in.pos[2] + in.scale[2] * 0.5f;
      const bool in_d2 = ccx > 288.0f && ccx < 800.0f &&
                         ccz > 288.0f && ccz < 800.0f;
      if (in_d2) {
        if (in.scale[1] > 1.0f ||
            (in.seed != 9u && in.seed != 12u &&
             in.seed != 15u)) return 117;
        ++d2_tiles;
      }
    }
    if (d2_tiles < 50) return 118;
    auto none = make_city_scene(12000, 42, {});
    for (const Instance& in : none)
      if (in.seed == 8u || in.seed == 9u ||
          in.seed == 12u || in.seed == 13u ||
          in.seed == 15u) return 119;
    std::vector<int64_t> hostile(200, -5);
    hostile.push_back(2);
    auto hv = make_city_scene(12000, 42, hostile);
    if (hv.size() != 12000) return 120;
    std::printf("scene dynamic clearing d2_tiles=%d\n", d2_tiles);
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
    Camera low; low.pitch = 0.25f;  // grazing: sky tap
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
      if (in.step(ic, std::nan("")) || in.moving()) return 111;
      in.fling(100.0f, 0.0f);
      if (in.vx > 3.0f) return 48;
    }
    std::printf("camera ok eye=%.0f,%.0f,%.0f\n", e0[0], e0[1], e0[2]);
  }
  // Unit-box winding lock (visual streaks investigation):
  // cross(b-a, c-a) == -normal on every face, and with the
  // attract camera the camera-facing faces (+x, +z, top)
  // project to positive framebuffer signed area (front
  // under VK_FRONT_FACE_COUNTER_CLOCKWISE) while the far
  // faces project negative (culled). If either fact flips,
  // buildings render inside-out as streaks.
  {
    for (int f = 0; f < 6; ++f) {
      const auto& a = kUnitBox[f * 4];
      const auto& b = kUnitBox[f * 4 + 1];
      const auto& c = kUnitBox[f * 4 + 2];
      float u[3], v[3];
      for (int i = 0; i < 3; ++i) {
        u[i] = b.pos[i] - a.pos[i];
        v[i] = c.pos[i] - a.pos[i];
      }
      const float cr[3] = {u[1]*v[2]-u[2]*v[1],
                           u[2]*v[0]-u[0]*v[2],
                           u[0]*v[1]-u[1]*v[0]};
      const float dot = cr[0]*a.normal[0] + cr[1]*a.normal[1] +
                        cr[2]*a.normal[2];
      if (dot != -1.0f) return 50;
    }
    // Attract pitch sits above the grazing streak zone
    // (0.92 rad; 0.85 foreground-streaked, 1.0 flat).
    if (!(Camera::kAttractPitch > 0.62f &&
          Camera::kAttractPitch < 1.1f &&
          Camera::kMinPitch > 0.25f))
      return 49;
    Camera cam;
    cam.yaw = 0.6f;
    cam.pitch = Camera::kAttractPitch;
    cam.distance = Camera::kAttractDistance;
    float vp[16];
    camera_view_proj(cam, 16.0f/9.0f, 150.0f, vp);
    // Face order: -z, +z, -x, +x, +y, -y. Eye is +x/+z/above.
    const bool facing[6] = {false, true, false, true, true,
                            false};
    for (int f = 0; f < 6; ++f) {
      double area = 0;
      float px[4], py[4];
      for (int i = 0; i < 4; ++i) {
        const auto& p = kUnitBox[f * 4 + i];
        const float v[4] = {p.pos[0]*100, p.pos[1]*100,
                            p.pos[2]*100, 1.0f};
        float o[4] = {0, 0, 0, 0};
        for (int row = 0; row < 4; ++row)
          for (int col = 0; col < 4; ++col)
            o[row] += vp[col*4+row] * v[col];
        px[i] = o[0] / o[3];
        py[i] = o[1] / o[3];
      }
      for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        area += static_cast<double>(px[i]) * py[j] -
                static_cast<double>(px[j]) * py[i];
      }
      if (facing[f] != (area > 0)) return 51;
    }
    std::printf("box winding ok\n");
    // Attract framing lock (2027-01-02): the founding
    // PAIR (district 0 at origin + district 1 one plot
    // east, combined 1024x512 m) is centred in frame at
    // kAttractTarget/Distance/Pitch (1500 m host
    // projection: corners NDC x -0.68..0.72), so the
    // cleared playable town -- not the 2.6 km decorative
    // grid -- dominates what the player sees first.
    // Targeting the origin instead pushed the town into
    // the right half and cropped district 1 (CI
    // 53263146160 screenshot). Near corner sits below
    // the HUD band, so only x-centring/width and the
    // far edge staying in frame are locked.
    {
      Camera ac;
      ac.target_x = Camera::kAttractTargetX;
      ac.target_z = Camera::kAttractTargetZ;
      ac.yaw = 0.6f;
      ac.pitch = Camera::kAttractPitch;
      ac.distance = Camera::kAttractDistance;
      float avp[16];
      camera_view_proj(ac, 16.0f / 9.0f, 150.0f, avp);
      const float corners[4][2] = {{-256, -256}, {768, 256},
                                   {768, -256}, {-256, 256}};
      float mnx = 9.0f, mxx = -9.0f;
      for (const auto& c : corners) {
        const float v[4] = {c[0], 0.0f, c[1], 1.0f};
        float o[4] = {0, 0, 0, 0};
        for (int row = 0; row < 4; ++row)
          for (int col = 0; col < 4; ++col)
            o[row] += avp[col * 4 + row] * v[col];
        if (o[3] <= 0) return 52;
        const float nx = o[0] / o[3], ny = o[1] / o[3];
        if (nx < -1.0f || nx > 1.0f || ny < -1.0f)
          return 53;
        if (nx < mnx) mnx = nx;
        if (nx > mxx) mxx = nx;
      }
      if (mxx - mnx < 1.80f) return 114;  // town dominates (8as: 1.88)
      if (mnx + mxx < -0.20f || mnx + mxx > 0.20f)
        return 115;  // pair centred, not pushed right
      std::printf("attract framing ok width=%.2f\n",
                  mxx - mnx);
    }
  }
  // ADR 0021 slice 4: placement projection positions.
  {
    astivale::sim::PlacementGrid g(2);
    if (!g.place(0, 5, 7)) return 60;
    if (!g.reserve(1, 0, 0)) return 61;
    auto ps = make_placement_scene(g, 100);
    if (ps.size() != 2) return 62;
    // District 0 (slice 8j 7.2 m footprint, inset 0.4):
    // -256 + 5*8 + 0.4 = -215.6, z -199.6; min 6 floors.
    if (ps[0].pos[0] != -215.6f || ps[0].pos[2] != -199.6f)
      return 63;
    if (ps[0].scale[0] != 7.2f || ps[0].scale[2] != 7.2f ||
        ps[0].scale[1] < 19.2f || ps[0].scale[1] > 67.2f)
      return 64;
    // District 1 is spiral (1,0): 256+1, -256+1; ghost.
    if (ps[1].pos[0] != 257.0f || ps[1].pos[2] != -255.0f)
      return 65;
    if (ps[1].scale[1] != 3.2f || ps[1].seed != 0xffffffffu) return 66;
    if (make_placement_scene(g, 1).size() != 1) return 67;
    if (!make_placement_scene(g, 0).empty()) return 68;
    auto merged = overlay_placement(make_city_scene(10, 42), ps);
    if (merged.size() != 10) return 69;
    if (merged[8].pos[0] != -215.6f ||
        merged[9].seed != 0xffffffffu) return 70;
    if (overlay_placement(make_city_scene(1, 42), ps).size() != 1)
      return 71;
    std::printf("placement scene ok instances=2 ghost=1\n");
    // Slice 5b ghost size: a reserved 2x2 service footprint
    // projects as 4 amber ghost instances at its 4 cells.
    astivale::sim::PlacementGrid fg(1);
    if (!fg.reserve_rect(0, 10, 10, 2, 2)) return 72;
    auto ghosts = make_placement_scene(fg, 100);
    if (ghosts.size() != 4) return 73;
    for (const auto& gi : ghosts)
      if (gi.seed != 0xffffffffu || gi.scale[1] != 3.2f)
        return 74;
    if (!fg.complete_rect(0, 10, 10, 2, 2)) return 75;
    auto built = make_placement_scene(fg, 100);
    if (built.size() != 4) return 76;
    for (const auto& bi : built)
      if (bi.seed == 0xffffffffu || bi.scale[1] < 19.2f ||
          bi.scale[0] != 7.2f)
        return 77;
    // Player buildings never carry the backdrop flag or a
    // reserved ground seed (full palette colour in shader).
    for (const auto& bi : built)
      if ((bi.seed & kBackdropSeedBit) != 0u || bi.seed <= 15u)
        return 121;
    std::printf("footprint ghost ok 2x2=4 amber\n");
  }
  // Tap preview ghost: valid amber 2-floor, blocked red,
  // edge-clipped, unknown tool/district empty.
  {
    astivale::sim::PlacementGrid g(1);
    auto ok = make_preview_scene(g, 0, 10, 10, 3);  // 2x2
    if (ok.size() != 4) return 80;
    for (const auto& in : ok)
      if (in.seed != 0xffffffffu || in.scale[1] != 6.4f)
        return 81;
    if (!g.place(0, 11, 11)) return 82;
    auto blocked = make_preview_scene(g, 0, 10, 10, 3);
    if (blocked.size() != 4) return 83;
    for (const auto& in : blocked)
      if (in.seed != 0xfffffffeu) return 84;
    auto edge = make_preview_scene(g, 0, 63, 63, 3);
    if (edge.size() != 1 || edge[0].seed != 0xfffffffeu)
      return 85;
    if (!make_preview_scene(g, 0, 0, 0, 99).empty())
      return 86;
    if (!make_preview_scene(g, 5, 0, 0, 1).empty())
      return 87;
    std::printf("preview ghost ok valid/blocked/edge\n");
  }

  // ADR 0023 slice 3a: road projection (flat full-cell
  // asphalt slabs, deterministic order, budget truncation).
  {
    astivale::sim::PlacementGrid bg(2);
    astivale::sim::RoadGrid rg(2);
    // L segment (2,3)->(5,5): 4 + 2 = 6 fresh cells.
    auto fresh = rg.add_segment(bg, 0, 2, 3, 5, 5);
    if (!fresh || *fresh != 6) return 90;
    if (!rg.add_segment(bg, 1, 0, 0, 0, 2)) return 91;
    auto rs = make_road_scene(rg, 100);
    if (rs.size() != 9) return 92;
    for (const auto& in : rs)
      if (in.seed != kRoadSeed || in.scale[0] != 8.0f ||
          in.scale[1] != 0.3f || in.scale[2] != 8.0f ||
          in.pos[1] != 0.0f)
        return 93;
    // First cell (2,3) district 0: -256+16, -256+24.
    if (rs[0].pos[0] != -240.0f || rs[0].pos[2] != -232.0f)
      return 94;
    // District 1 spiral (1,0) cell (0,0): 256, -256; it
    // follows all district-0 cells (order district,z,x).
    if (rs[6].pos[0] != 256.0f || rs[6].pos[2] != -256.0f)
      return 95;
    // Adjacent cells tile without gaps (continuous street).
    if (rs[1].pos[0] - rs[0].pos[0] != 8.0f) return 96;
    if (make_road_scene(rg, 4).size() != 4) return 97;
    if (!make_road_scene(rg, 0).empty()) return 98;
    astivale::sim::RoadGrid empty(0);
    if (!make_road_scene(empty, 10).empty()) return 99;
    std::printf("road scene ok cells=9 flat asphalt\n");
  }

  // Slice 8y street trees: founding cross (127 road cells)
  // yields 31 trees (every 4th cell, junction once), all
  // seed 14, canopy inside its road cell, deterministic,
  // budget-truncated, empty on hostile budget.
  {
    astivale::sim::PlacementGrid bg(1);
    astivale::sim::RoadGrid rg(1);
    if (!rg.add_segment(bg, 0, 0, 32, 63, 32)) return 140;
    if (!rg.add_segment(bg, 0, 32, 0, 32, 63)) return 141;
    auto trees = make_street_tree_scene(rg, 1000);
    if (trees.size() != 31) return 142;
    for (const auto& in : trees) {
      if (in.seed != kTreeSeed || in.scale[0] != 2.4f ||
          in.scale[2] != 2.4f || in.pos[1] != 0.0f ||
          (in.scale[1] != 4.8f && in.scale[1] != 6.4f))
        return 143;
      const int64_t cx = static_cast<int64_t>(
          (in.pos[0] + 256.0f) / 8.0f);
      const int64_t cz = static_cast<int64_t>(
          (in.pos[2] + 256.0f) / 8.0f);
      if (!rg.is_road(0, cx, cz) || (cx + cz) % 4 != 0)
        return 144;
      if (in.pos[0] < -256.0f || in.pos[0] > 253.6f ||
          in.pos[2] < -256.0f || in.pos[2] > 253.6f)
        return 145;
    }
    if (scene_checksum(trees) !=
        scene_checksum(make_street_tree_scene(rg, 1000)))
      return 146;
    if (make_street_tree_scene(rg, 5).size() != 5)
      return 147;
    if (!make_street_tree_scene(rg, 0).empty()) return 148;
    astivale::sim::RoadGrid empty(0);
    if (!make_street_tree_scene(empty, 10).empty())
      return 149;
    std::printf("street trees ok n=31 cross deterministic\n");
  }

  // ADR 0023 slice 3b: road drag preview core.
  {
    astivale::sim::PlacementGrid bg(1);
    astivale::sim::RoadGrid rg(1);
    auto ok = make_road_preview_scene(rg, bg, 0, 2, 3, 5, 5);
    if (ok.size() != 6) return 100;
    for (const auto& in : ok)
      if (in.seed != 0xffffffffu || in.scale[1] != 0.6f)
        return 101;
    if (!bg.place(0, 4, 3)) return 102;
    auto blocked =
        make_road_preview_scene(rg, bg, 0, 2, 3, 5, 5);
    if (blocked.size() != 6) return 103;
    for (const auto& in : blocked)
      if (in.seed != 0xfffffffeu) return 104;
    // Reverse drag: same L mirrored, still 6 cells.
    if (make_road_preview_scene(rg, bg, 0, 5, 5, 2, 3)
            .size() != 6)
      return 105;
    // Hostile / unknown district fail closed.
    if (!make_road_preview_scene(rg, bg, 0, -1, 0, 5, 5)
             .empty())
      return 106;
    if (!make_road_preview_scene(rg, bg, 0, 0, 0, 64, 5)
             .empty())
      return 107;
    if (!make_road_preview_scene(rg, bg, 3, 0, 0, 5, 5)
             .empty())
      return 108;
    // Single cell segment.
    if (make_road_preview_scene(rg, bg, 0, 9, 9, 9, 9)
            .size() != 1)
      return 109;
    std::printf("road preview ok amber/red/hostile\n");
  }
// ADR 0025 option B slice 1: aggregate projection.
  {
    astivale::sim::PlacementGrid bg(1);
    astivale::sim::RoadGrid rg(1);
    if (!rg.add_segment(bg, 0, 2, 32, 61, 32)) return 114;
    if (!bg.place(0, 10, 10)) return 115;
    // Founding scale: (800+240)/4 - 1 occupied = 259.
    auto proj = make_aggregate_projection(bg, rg, 0, 800, 240, 1000);
    if (proj.size() != 259) return 116;
    auto again = make_aggregate_projection(bg, rg, 0, 800, 240, 1000);
    if (scene_checksum(proj) != scene_checksum(again)) return 117;
    int distinct_seeds = 0;
    for (const auto& in : proj) {
      if (!is_projection_seed(in.seed)) return 118;
      // 8bd: landmarks reach 9 floors (28.8 m).
      if (in.scale[1] < 6.4f || in.scale[1] > 28.81f) return 119;
      // 8s: footprint varies 6.2..7.0, below player 7.2.
      if (in.scale[0] < 6.19f || in.scale[0] > 7.01f ||
          in.scale[0] != in.scale[2]) return 136;
      bool seen = false;
      for (const auto& other : proj) {
        if (&other == &in) break;
        if (other.seed == in.seed) { seen = true; break; }
      }
      if (!seen) ++distinct_seeds;
      const int64_t cx = static_cast<int64_t>((in.pos[0] + 256.0f) / 8.0f);
      const int64_t cz = static_cast<int64_t>((in.pos[2] + 256.0f) / 8.0f);
      if (bg.occupied(0, cx, cz) || bg.reserved(0, cx, cz) ||
          rg.is_road(0, cx, cz))
        return 120;
    }
    // Shrinks as real placement grows; cap + budget + hostile.
    for (int64_t x = 0; x < 59; ++x)
      if (!bg.place(0, x, 0)) return 121;
    if (make_aggregate_projection(bg, rg, 0, 800, 240, 1000).size() != 200)
      return 122;
    if (make_aggregate_projection(bg, rg, 0, 100000, 100000, 1000).size() != 260)
      return 123;  // 320 cap - 60 occupied
    if (make_aggregate_projection(bg, rg, 0, 800, 240, 10).size() != 10)
      return 124;
    if (!make_aggregate_projection(bg, rg, 1, 800, 240, 100).empty())
      return 125;
    if (!make_aggregate_projection(bg, rg, 0, -1, 240, 100).empty())
      return 126;
    if (!make_aggregate_projection(bg, rg, 0, 0, 0, 100).empty())
      return 127;
    if (distinct_seeds < 200) return 137;  // 8r varied facades
    if (is_projection_seed(kBackdropSeedBit | kProjectionSeedBit))
      return 138;
    if (projection_seed(0xffffffffu) != 0x7fffffffu) return 139;
    std::printf("aggregate projection ok n=259 shrink/cap/hostile\n");
    // Slice 7u: density tiers. Founding unchanged
    // (2-5 floors); megacity density (~37 homes/cell,
    // 7q) reads 16-31 floors; tier edges
    // exact at 1/4/16/64 units per cell; hostile low.
    astivale::sim::PlacementGrid dg(1);
    astivale::sim::RoadGrid dr(1);
    auto mega = make_aggregate_projection(dg, dr, 0,
                                          150000, 0, 1000);
    if (mega.empty()) return 128;
    for (const auto& in : mega)
      if (in.scale[1] < 51.19f || in.scale[1] > 99.21f)
        return 129;
    if (projection_floors(0, 4095, 0) != 2) return 130;
    if (projection_floors(0, 4096, 0) != 4) return 131;
    if (projection_floors(0, 16384, 0) != 8) return 132;
    if (projection_floors(0, 65536, 0) != 16) return 133;
    if (projection_floors(0, 262144, 0) != 24) return 134;
    if (projection_floors(3, -5, -5) != 5) return 135;
    std::printf("density tiers ok mega=16-31 floors\n");
  }
  // Slice 8ba drop shadows: standing buildings only,
  // offset -x/-z by height, capped, deterministic.
  {
    std::vector<Instance> bs = {
        {{0, 0, 0}, {7, 16, 7}, 100u},
        {{10, 0, 0}, {7, 3.2f, 7}, 0x40000005u},
        {{20, 0, 0}, {8, 0.3f, 8}, 0xfffffffd},
        {{30, 0, 0}, {2.4f, 6.4f, 2.4f}, 14u},
        {{40, 0, 0}, {7, 60, 7}, 0x80000064u}};
    auto sh = make_building_shadows(bs, 640);
    if (sh.size() != 2) return 140;
    if (sh[0].seed != kShadowSeed || sh[0].scale[1] != 0.28f)
      return 141;
    if (!(sh[0].pos[0] < 0.0f && sh[0].pos[2] < 0.0f))
      return 142;
    if (make_building_shadows(bs, 1).size() != 1) return 143;
    if (!make_building_shadows(bs, 0).empty()) return 144;
    std::printf("building shadows ok n=2 offset/cap\n");
  }
  // Slice 8bd skyline variance: founding tier mostly
  // 2-5 floors with a rare 7-9 floor landmark share.
  {
    int landmarks = 0, low = 0;
    for (uint32_t h = 0; h < 20000; ++h) {
      const int64_t f = projection_floors(
          hash32(h * 2654435761u), 1000, 300);
      if (f >= 7 && f <= 9) ++landmarks;
      else if (f >= 2 && f <= 5) ++low;
      else return 145;
    }
    if (landmarks < 400 || landmarks > 1200) return 146;
    if (low + landmarks != 20000) return 147;
    std::printf("skyline variance ok landmarks=%d/20000\n",
                landmarks);
  }
  // Slice 8be rooftop details: tall standing buildings
  // only, box sits on roof inside footprint, capped.
  {
    std::vector<Instance> bs;
    for (int i = 0; i < 40; ++i)
      bs.push_back({{static_cast<float>(i * 10), 0, 0},
                    {7, 19.2f, 7}, 100u + i});
    bs.push_back({{500, 0, 0}, {7, 6.4f, 7}, 200u});
    bs.push_back({{520, 0, 0}, {7, 60, 7}, 0x80000064u});
    auto rt = make_rooftop_details(bs, 320);
    if (rt.size() < 10 || rt.size() > 40) return 148;
    for (const auto& r : rt) {
      if (r.seed != kRooftopSeed || r.pos[1] != 19.2f ||
          r.scale[1] != 1.2f)
        return 149;
    }
    if (make_rooftop_details(bs, 3).size() != 3) return 150;
    if (!make_rooftop_details(bs, 0).empty()) return 151;
    std::printf("rooftop details ok n=%zu cap/hostile\n",
                rt.size());
  }
  // Slice 8bh street lamps: every eighth road cell
  // offset from trees, capped, deterministic.
  {
    astivale::sim::PlacementGrid lb(1);
    astivale::sim::RoadGrid lr(1);
    if (!lr.add_segment(lb, 0, 0, 4, 31, 4)) return 156;
    auto lamps = make_street_lamp_scene(lr, 256);
    if (lamps.size() != 4) return 152;
    for (const auto& l : lamps)
      if (l.seed != kLampSeed || l.scale[1] != 5.6f)
        return 153;
    if (make_street_lamp_scene(lr, 2).size() != 2)
      return 154;
    if (!make_street_lamp_scene(lr, 0).empty()) return 155;
    std::printf("street lamps ok n=%zu cap/hostile\n",
                lamps.size());
  }
  // Slice 8bj parked cars: every sixth road cell,
  // four colour seeds, capped, deterministic.
  {
    astivale::sim::PlacementGrid cb(1);
    astivale::sim::RoadGrid cr(1);
    if (!cr.add_segment(cb, 0, 0, 4, 31, 4)) return 160;
    auto cars = make_parked_car_scene(cr, 256);
    if (cars.size() != 5) return 157;
    for (const auto& c : cars) {
      if (c.seed < kCarSeedBase || c.seed > kCarSeedBase + 3u ||
          c.scale[1] != 1.5f || c.pos[1] != 0.3f)
        return 158;
    }
    if (make_parked_car_scene(cr, 2).size() != 2) return 159;
    if (!make_parked_car_scene(cr, 0).empty()) return 161;
    std::printf("parked cars ok n=%zu cap/hostile\n",
                cars.size());
  }
  std::printf("scene ok checksum=%016llx bytes=%zu\n",
              static_cast<unsigned long long>(scene_checksum(a)),
              a.size() * sizeof(Instance));
  return 0;
}
