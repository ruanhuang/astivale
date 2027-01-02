#pragma once
// ADR 0019 slice 1: touch camera core (presentation only).
// Pure state + gesture math, host-testable; the renderer and
// Kotlin touch layer wire to it in later slices. Floats are
// fine here: camera never feeds sim state or saves.
// Every gesture fails closed: non-finite input mutates
// nothing, so a bad touch event can never NaN the view.
#include <cmath>
#include <optional>
#include <utility>

namespace astivale::render {

struct Camera {
  float target_x = 0.0f;   // world metres, ground plane
  float target_z = 0.0f;
  float yaw = 0.6f;        // radians around Y, wraps
  float pitch = 0.62f;     // elevation radians above horizon
  float distance = 2600.0f;  // metres from target to eye

  static constexpr float kMinDistance = 250.0f;
  static constexpr float kMaxDistance = 6000.0f;
  // ~19.5 deg floor [GT]: the old 0.25 rad attract pitch
  // (~14 deg) produced left-edge streaks on emulator
  // screenshots while the steep 0.62 rad shot was clean
  // (runs 53205350508/53206283393), so grazing pitches are
  // presentation-hostile; keep player tilt above them.
  static constexpr float kMinPitch = 0.34f;
  // Attract framing [GT, screenshot decides]: ~30 deg,
  // distance below. Streak hunt closed 2027-01-02 (single-instance
  // shot clean; streaks were density/framing), so move
  // closer than the old 3.4 km / 25 deg where the 2.6 km
  // city read as a small flat diamond; still below the
  // clean steep shot (0.62 rad) and above grazing.
  // Shared by renderer + shell seed so the first gesture
  // does not jump.
  // Clearing screenshot (CI 53230873472) still read as a
  // streak slab at 0.52 rad/1500 m: the camera sat inside
  // the decorative ring and foreground roofs filled the
  // frame. Steeper + closer (city-builder default view)
  // puts the eye above the ring looking into the clearing.
  // 1.0 rad (CI 53258272196) read top-down/flat with
  // foreground streaks remaining, so back off one variable
  // to 0.92 rad; screenshot decides.
  // 0.80 rad (2027-01-02, slice 8ac): 0.92 read as a flat
  // carpet in seed screenshots (CI 53310174384) even with
  // checker/border; one pitch step lower (~46 deg) shows
  // facades/window bands (8z) while staying above the
  // 0.62 clean-shot floor. Screenshot decides.
  // 0.74 rad (2027-01-02, slice 8ax): 1100 m / 0.80
  // seed shot (CI 53320647711) fills the frame but still
  // reads flat carpet; one pitch step lower (~42 deg)
  // shows more facade while host framing stays in frame
  // (x -0.90..0.99, width 1.89). Screenshot decides.
  // 0.70 rad (2027-01-03, slice 8bt): 1100 m / 0.74
  // seed shot (CI 53328236952) is bright enough after
  // the 8bn ambient lift but roofs still dominate;
  // one pitch step lower (~40 deg) shows facades.
  // Screenshot decides.
  static constexpr float kAttractPitch = 0.70f;
  // 1500 m frames the 512 m founding district (cleared in
  // the decorative scene, scene.hpp) with the backdrop
  // skyline behind it; 2500 m framed the whole 2.6 km
  // decorative grid and read as a flat roof slab
  // (screenshot 2027-01-02). 1800 m left the projected
  // town at ~40% frame width with backdrop confetti
  // dominating the edges (CI 53235793470); host projection
  // at 1500 m: district corners NDC x -0.45..0.43,
  // y -0.32..0.94 (1300 m crops the near corner, y 1.10),
  // so 1500 m is the closest distance keeping the whole
  // district in frame. Screenshot decides.
  // 1350 m (2027-01-02): at 1500 m the centred founding
  // pair spanned 70% of frame width and the backdrop
  // still took a large share (CI 53266175772 screenshot);
  // one distance step closer, framing lock below still
  // keeps the pair in frame. Screenshot decides.
  // 1200 m (2027-01-02, slice 7r): seed screenshot at
  // 1350 m (CI 53282713671) still read dark backdrop
  // dominating the edges with the town centred; one
  // distance step closer, framing lock in test_scene
  // still keeps the founding pair in frame (width
  // 1.54 -> ~1.7 NDC). Screenshot decides; revert this
  // one variable if the near corner/HUD collide.
  // 1100 m (2027-01-02, slice 8as): seed screenshot at
  // 1200 m / pitch 0.80 / backdrop 0.50 still read flat
  // carpet with backdrop taking the top band (CI
  // 53317159583, 8ar verdict); one distance step closer
  // raises the founding pair's frame share (host width
  // 1.73 -> 1.88 NDC, corners x -0.90..0.98 still in
  // frame; 1050 m would crop x to 1.03). Screenshot
  // decides; revert this one variable if HUD collides.
  static constexpr float kAttractDistance = 1100.0f;
  // Founding pair centre (2027-01-02 screenshot audit):
  // district 0 sits at the origin and district 1 one plot
  // east (spiral (1,0)), so targeting the origin pushed
  // the playable town into the right half and cropped
  // district 1 at the frame edge (CI 53263146160). Aim
  // at the pair midpoint instead: host projection of the
  // combined 1024x512 m founding land at 1500 m / pitch
  // 0.92 spans NDC x -0.68..0.72 (70% of frame width,
  // centred), near corner below the HUD as before.
  // Shared by attract orbit, fixed shot and player seed.
  static constexpr float kAttractTargetX = 256.0f;
  static constexpr float kAttractTargetZ = 0.0f;
  static constexpr float kMaxPitch = 1.35f;   // ~77 deg: plan view
  static constexpr float kMaxTargetRadius = 4000.0f;
  // One full-screen drag pans roughly one view width at the
  // target depth [GT, tune on device at final].
  static constexpr float kPanPerScreen = 1.6f;

  void reset() { *this = Camera{}; }

  // One-finger drag: grab-the-world pan. Dragging right
  // moves the target along camera-left, so the city follows
  // the finger. dx/dy are fractions of screen width/height.
  bool pan(float dx_frac, float dy_frac) {
    if (!std::isfinite(dx_frac) || !std::isfinite(dy_frac))
      return false;
    const float scale = distance * kPanPerScreen;
    // Camera forward on the ground points from eye to target:
    // (-sin yaw, -cos yaw); camera right is (cos yaw, -sin yaw)
    // in (x, z). Screen-down drag pulls the world toward the
    // viewer, i.e. target moves along +forward ground dir.
    const float rx = std::cos(yaw), rz = -std::sin(yaw);
    const float fx = -std::sin(yaw), fz = -std::cos(yaw);
    target_x += (-dx_frac * rx + dy_frac * fx) * scale;
    target_z += (-dx_frac * rz + dy_frac * fz) * scale;
    clamp_target();
    return true;
  }

  // Pinch: factor > 1 (fingers apart) zooms in.
  bool zoom(float factor) {
    if (!std::isfinite(factor) || factor <= 0.0f) return false;
    distance = clamp(distance / factor, kMinDistance,
                     kMaxDistance);
    return true;
  }

  // Two-finger rotate / twist, radians; yaw wraps to (-pi, pi].
  bool rotate(float dyaw) {
    if (!std::isfinite(dyaw)) return false;
    yaw = wrap(yaw + dyaw);
    return true;
  }

  // Two-finger vertical drag tilts between skyline and plan.
  bool tilt(float dpitch) {
    if (!std::isfinite(dpitch)) return false;
    pitch = clamp(pitch + dpitch, kMinPitch, kMaxPitch);
    return true;
  }

  // Eye position for the renderer; target height is a
  // presentation choice (downtown aim) passed by the caller.
  void eye(float out[3], float target_height) const {
    const float horiz = distance * std::cos(pitch);
    out[0] = target_x + std::sin(yaw) * horiz;
    out[1] = target_height + distance * std::sin(pitch);
    out[2] = target_z + std::cos(yaw) * horiz;
  }

 private:
  static float clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }
  static float wrap(float a) {
    constexpr float kPi = 3.14159265358979323846f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a <= -kPi) a += 2.0f * kPi;
    return a;
  }
  void clamp_target() {
    const float r2 = target_x * target_x + target_z * target_z;
    if (r2 > kMaxTargetRadius * kMaxTargetRadius) {
      const float s = kMaxTargetRadius / std::sqrt(r2);
      target_x *= s;
      target_z *= s;
    }
  }
};


// Column-major view-projection (Vulkan clip space, y
// flipped), fovY 0.55 rad telephoto from the skyline
// framing evidence in vulkan_renderer.cpp. Host-tested:
// target projects to NDC centre, above-target projects up
// (negative NDC y), behind-eye has w < 0.
inline void camera_view_proj(const Camera& cam, float aspect,
                             float target_height, float out[16]) {
  float eye[3];
  cam.eye(eye, target_height);
  float fwd[3] = {cam.target_x - eye[0],
                  target_height - eye[1],
                  cam.target_z - eye[2]};
  const float fl = std::sqrt(fwd[0]*fwd[0] + fwd[1]*fwd[1] +
                             fwd[2]*fwd[2]);
  for (float& v : fwd) v /= fl;
  // right = normalize(cross(fwd, world_up)) = (-fwd.z, 0, fwd.x)
  float right[3] = {-fwd[2], 0.0f, fwd[0]};
  const float rl = std::sqrt(right[0]*right[0] + right[2]*right[2]);
  right[0] /= rl; right[2] /= rl;
  const float up[3] = {right[1]*fwd[2] - right[2]*fwd[1],
                       right[2]*fwd[0] - right[0]*fwd[2],
                       right[0]*fwd[1] - right[1]*fwd[0]};
  float view[16] = {};
  view[0] = right[0]; view[4] = right[1]; view[8] = right[2];
  view[1] = up[0];    view[5] = up[1];    view[9] = up[2];
  view[2] = -fwd[0];  view[6] = -fwd[1];  view[10] = -fwd[2];
  view[12] = -(right[0]*eye[0] + right[1]*eye[1] + right[2]*eye[2]);
  view[13] = -(up[0]*eye[0] + up[1]*eye[1] + up[2]*eye[2]);
  view[14] = fwd[0]*eye[0] + fwd[1]*eye[1] + fwd[2]*eye[2];
  view[15] = 1.0f;
  const float f = 1.0f / std::tan(0.5f * 0.55f);
  const float near_z = 10.0f, far_z = 9000.0f;
  float proj[16] = {};
  proj[0] = f / aspect;
  proj[5] = -f;
  proj[10] = far_z / (near_z - far_z);
  proj[11] = -1.0f;
  proj[14] = (near_z * far_z) / (near_z - far_z);
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r) {
      float sum = 0.0f;
      for (int k = 0; k < 4; ++k) sum += proj[k*4+r] * view[c*4+k];
      out[c*4+r] = sum;
    }
}

// ADR 0019 slice 3 preparatory: screen NDC -> ground-plane
// point (y=0) for tap picking. NDC x right, y down-positive
// as delivered by touch (Vulkan flip undone here). Fails
// closed (nullopt) on non-finite input, a ray that never
// descends to the ground, or a hit behind the eye.
inline std::optional<std::pair<float, float>> camera_ground_point(
    const Camera& cam, float aspect, float target_height,
    float ndc_x, float ndc_y) {
  if (!std::isfinite(aspect) || aspect <= 0.0f ||
      !std::isfinite(ndc_x) || !std::isfinite(ndc_y))
    return std::nullopt;
  float eye[3];
  cam.eye(eye, target_height);
  float fwd[3] = {cam.target_x - eye[0], target_height - eye[1],
                  cam.target_z - eye[2]};
  const float fl = std::sqrt(fwd[0]*fwd[0] + fwd[1]*fwd[1] +
                             fwd[2]*fwd[2]);
  for (float& v : fwd) v /= fl;
  float right[3] = {-fwd[2], 0.0f, fwd[0]};
  const float rl = std::sqrt(right[0]*right[0] + right[2]*right[2]);
  right[0] /= rl; right[2] /= rl;
  const float up[3] = {right[1]*fwd[2] - right[2]*fwd[1],
                       right[2]*fwd[0] - right[0]*fwd[2],
                       right[0]*fwd[1] - right[1]*fwd[0]};
  const float f = 1.0f / std::tan(0.5f * 0.55f);
  // Clip: x_ndc = (f/aspect) * (p.right)/(p.-fwd) etc. with
  // y flipped; invert: dir = fwd + right*(ndc_x*aspect/f)
  // + up*(-ndc_y/f) for touch y down-positive.
  const float ax = ndc_x * aspect / f;
  const float ay = -ndc_y / f;
  const float dir[3] = {fwd[0] + right[0]*ax + up[0]*ay,
                        fwd[1] + right[1]*ax + up[1]*ay,
                        fwd[2] + right[2]*ax + up[2]*ay};
  if (dir[1] >= -1e-6f) return std::nullopt;
  const float t = -eye[1] / dir[1];
  if (t <= 0.0f || !std::isfinite(t)) return std::nullopt;
  return std::pair<float, float>{eye[0] + dir[0]*t,
                                 eye[2] + dir[2]*t};
}

// ADR 0019 slice 4 core: pan inertia. Velocity in screen
// fractions/second, exponential decay (half-life ~0.18 s
// [GT]); step() pans the camera and reports whether motion
// remains, so the shell stops scheduling frames when still.
// Non-finite velocity/dt fails closed and stops motion.
struct CameraInertia {
  float vx = 0.0f;  // screen-width fractions per second
  float vy = 0.0f;
  static constexpr float kDecayPerSec = 3.8f;
  static constexpr float kStopSpeed = 0.02f;
  void fling(float nvx, float nvy) {
    if (!std::isfinite(nvx) || !std::isfinite(nvy)) {
      vx = vy = 0.0f;
      return;
    }
    const float cap = 3.0f;
    vx = nvx < -cap ? -cap : (nvx > cap ? cap : nvx);
    vy = nvy < -cap ? -cap : (nvy > cap ? cap : nvy);
  }
  void stop() { vx = vy = 0.0f; }
  bool moving() const {
    return vx * vx + vy * vy > kStopSpeed * kStopSpeed;
  }
  bool step(Camera& cam, float dt_sec) {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0f || !moving()) {
      if (!std::isfinite(dt_sec)) stop();
      return false;
    }
    const float dt = dt_sec > 0.1f ? 0.1f : dt_sec;
    if (!cam.pan(vx * dt, vy * dt)) { stop(); return false; }
    const float keep = std::exp(-kDecayPerSec * dt);
    vx *= keep;
    vy *= keep;
    if (!moving()) stop();
    return moving();
  }
};

}  // namespace astivale::render
