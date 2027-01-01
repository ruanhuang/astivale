# Astivale: City Builder

Android city-building game with a custom narrow native engine:
C++20 simulation core, Vulkan renderer, Kotlin shell.
Aggregate tables are authoritative; visible people and vehicles are
deterministic projections. Simulation is deterministic (integer and
fixed-point, command log per tick) and platform-independent.

Status: Phase 0 prototypes mostly written; Phase 1 foundations
started (log ring, headless runner, command-log/snapshot/save
codecs with corruption tests, save-store schema/generation rules).
First on-device run (v0.0.1, Galaxy A32 SM-A325F/DS, Android 13)
crashed on launch; v0.0.2 hardens the Vulkan/shell failure paths
and shows any remaining error on screen instead of dying. CI builds host tests (ASan/UBSan +
TSan) plus a debug APK (GameActivity shell, arm64-v8a, 16 KB
alignment checked, Vulkan instanced-city prototype with on-screen
frame stats). Nothing here is a playable game yet; device
performance is unverified until the P3 on-device soak returns.

Layout follows the master plan: `native/core`, `native/sim`,
`native/save`, `native/presentation`, `native/render`,
`native/platform`, `native/bridge`, `app`, `shaders`, `data`,
`tools`, `tests`, `bench`, `third_party`, `docs`.
