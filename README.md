# Astivale: City Builder

Android city-building game with a custom narrow native engine:
C++20 simulation core, Vulkan renderer, Kotlin shell.
Aggregate tables are authoritative; visible people and vehicles are
deterministic projections. Simulation is deterministic (integer and
fixed-point, command log per tick) and platform-independent.

Status: Phase 0 (feasibility prototypes). CI builds host tests plus a
debug APK (GameActivity shell, arm64-v8a, 16 KB alignment checked).
Nothing here is a playable
game yet; performance numbers are hypotheses until benchmarked.

Layout follows the master plan: `native/core`, `native/sim`,
`native/save`, `native/presentation`, `native/render`,
`native/platform`, `native/bridge`, `app`, `shaders`, `data`,
`tools`, `tests`, `bench`, `third_party`, `docs`.
