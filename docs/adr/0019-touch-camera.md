# ADR 0019: Touch camera + district tap target (design)

Status: slices 1-2 written locally 2027-01-02, pending CI.
Slice 2: camera_view_proj extracted to camera.hpp
(host-tested projection), renderer attract orbit now
builds a Camera (3900/1100, target y=150) through it;
player gestures replace the timed yaw in slice 3.

The renderer auto-orbits on a timer; a playable slice needs
the player to pan/zoom/rotate and tap a district. Camera is
presentation only: it never feeds sim state, command log or
saves, so floats and device-dependent gestures cannot break
determinism.

Slices, each with acceptance tests:

- Slice 1 (pure core, done locally): `render/camera.hpp`
  target/yaw/pitch/distance; grab-world pan scaled by
  distance, pinch zoom clamped 250-6000 m, yaw wrap, pitch
  clamp ~14-77 degrees (skyline to plan), target radius
  clamp 4 km, non-finite gesture input rejected with no
  mutation, eye() consistent with distance. Host tests in
  test_scene.
- Slice 2 (renderer wiring): Vulkan renderer takes Camera
  instead of the timed orbit; auto-orbit only until the
  first touch (attract mode), then player control. Overlay
  shows district under screen centre.
- Slice 3 preparatory cores written locally 2027-01-02:
  camera_ground_point (NDC -> ground ray, fail closed on
  sky/NaN, round-trips with projection) + spiral_index
  inverse in geography.hpp (round-trip 10000 indices).
  Shell combines: ground point -> cell -> district id.
- Slice 3 (Kotlin gestures): one-finger pan, pinch zoom,
  two-finger rotate/tilt via JNI nativeCameraGesture;
  tap (short, low movement) selects the district under the
  tap for the palette, replacing the D0-D3 cycle button.
  District picking needs the district geography layout
  (ADR 0013) projected through the same view-projection;
  picking math host-tested before wiring.
- Slice 4 (feel): inertia/damping, double-tap zoom step,
  edge pan limits per city size. Tuned on the emulator for
  correctness only; feel/FPS on Galaxy A32 at final.

Not in scope: free-fly, first-person, minimap (later ADR).
Final-only unchanged: no intermediate APK to Nam.
