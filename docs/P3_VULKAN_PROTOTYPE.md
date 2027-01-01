# Phase 0 P3 — Vulkan instance scene prototype (design note)

Status: steps 1-3 written 2027-01-01. Shaders CI-verified in run
53114269238; renderer + scene pushed b950c20 (CI run 53115742397).
Thermal status listener + instance-count intent extra
(`--ei instances 12000|16000|20000`, default 12000, snapped in
`p3_config.hpp`, host-tested) written locally after that push;
CI/device unverified until the following push. Thermal codes log
as numbers from Kotlin; names in p3_config.hpp (3 = SEVERE).
Question (master plan 1.4): can a 12,000-20,000 instance city scene
hold the tier-L frame budget (30 FPS) for 30 minutes without thermal
collapse on a low-end phone? Only Nam's real phone can answer the
FPS/thermal part (final-only: measured at final, not via
intermediate owner testing); CI + emulator smoke prove builds,
shaders compile, and the APK packages.

## Scene

- One instanced box mesh (building), 20,000 instances max, per-instance
  data: position (vec3), scale (vec3), colour seed (uint). 32 B/instance
  packed => 640 KB instance buffer, updated only for dirty chunks.
- Ground plane + simple directional shading, no textures, no shadows
  in P3. Depth buffer, single render pass, swapchain FIFO (thermal
  honesty: no uncapped FPS numbers).
- Camera: fixed orbit path for the soak run so runs are comparable;
  instance count selectable 12k/16k/20k via intent extra for the
  device gate.
- Frame stats ring buffer (CPU frame ms, GPU timestamp if available),
  shown on screen and written to logcat once per second: p50/p95/p99
  frame time, instance count, thermal status (PowerManager API 29+).

## Implementation steps (queued units)

1. Shaders `shaders/instanced.vert/.frag` (this note) + CI shader
   compile check using the NDK's bundled `glslc` in the android job;
   SPIR-V embedded as generated headers, not committed binaries.
2. Native Vulkan bootstrap in `native/platform/`: instance, surface
   from GameActivity window, device/queue pick (Vulkan 1.1 floor),
   swapchain, pipeline; render loop on the GameActivity thread.
   No volk/VMA yet — direct loader via `vkGetInstanceProcAddr` keeps
   P3 dependency-free; adopt volk+VMA (MIT, provenance first) in
   Phase 2 if the prototype passes.
3. Instance buffer upload + orbit camera + stats overlay via logcat;
   self-verified by emulator smoke (docs/EMULATOR_GATE.md).

## Acceptance criteria

- CI: shaders compile to SPIR-V, APK builds, 16 KB check passes.
- Device (final only, Nam's phone): 20k instances, 30 min soak,
  p95 frame <= 33 ms at tier L settings, no THERMAL_STATUS_SEVERE,
  stats captured. Emulator numbers are never evidence.
- Fail path per plan: if Vulkan P3 fails on device, Phase 2 gate
  re-opens the GLES / existing-engine decision with an ADR.
