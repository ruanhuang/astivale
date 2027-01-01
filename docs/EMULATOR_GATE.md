# Emulator smoke gate (owner-approved 2027-01-01 16:39)

Rule (updated 2027-01-01 16:41, final-only): Nam does not test
intermediate builds. No APK is sent to Nam until the final
build; Muse self-verifies during development with CI + this
emulator smoke gate, and real-device checking happens only at
final. The final APK sent to Nam / released stays arm64-v8a
and is sent only when emulator smoke is green on the same
commit. The Muse VM has no hardware acceleration, so no
local emulator.

## How it runs

- CI job `emulator-smoke` (ubuntu-latest, KVM): builds
  `gradle :app:assembleDebug -PastivaleAbi=x86_64`, then
  `tools/emulator_smoke.sh` installs it on a headless
  android-34 google_apis x86_64 emulator (swiftshader), launches
  MainActivity, waits 15 s, captures screenshot + logcat
  (artifact `emulator-smoke`, retention 3 days).
- FAIL (Muse fixes it; nothing goes to Nam): install failure,
  process not alive after launch, empty screenshot, or
  FATAL EXCEPTION / ANR markers for the package in logcat.

## Limits

- Emulator evidence never replaces the real-device gate on
  Nam's Galaxy A32 (SM-A325F/DS) for Vulkan GPU/driver behaviour,
  FPS, or thermal. Swiftshader Vulkan may take error paths a
  real GPU does not (and vice versa); an on-screen error line
  with the process alive passes smoke but must be recorded.
- v0.0.2 was sent before this gate existed, is not recalled,
  and Nam does not need to test it.

## Evidence log

- Run 53123202459 (f12e105): cancelled at 25-min timeout; AVD
  home mismatch, emulator exited, adb hung. Fixed: pinned
  ANDROID_AVD_HOME, ini check, timeouts, image cache.
- Run 53126206003 (c60ac5e): host + android success,
  emulator-smoke FAILURE: process crash markers in logcat,
  native shell/save self-check lines absent. Cause not yet
  identified; smoke script now prints tag-filtered logcat
  (astivale/AndroidRuntime/DEBUG/libc) and startup breadcrumbs
  (JNI_OnLoad, android_main, onCreate) so the next run names
  the failing stage. Not green yet; nothing sent to Nam.
- Run 53127228577 (93768e7): root cause found via tag logcat:
  UnsatisfiedLinkError GameActivity.initializeNativeCode --
  game-activity static lib JNI symbols stripped by linker.
  Fix: --whole-archive around game-activity_static. Likely
  also the v0.0.1/v0.0.2 Galaxy A32 launch crash.
- Run 53128200154 (a14ee28): FIRST GREEN. host + android +
  emulator-smoke all success; artifact emulator-smoke 269,945 B
  (AVD no longer uploaded). Logcat: JNI_OnLoad, shell up
  pop=500 homes=1000, save self-check ok (SQLite WAL gen 1),
  Vulkan renderer init 12000 instances on SwiftShader;
  screenshot 640x320 shows overlay "ready: rendering save=ok"
  over the instanced city. Frame ms on SwiftShader (p50 ~193)
  is software rendering, not device evidence.
- Run 53133150642 (3f504ff): ALL SUCCESS. Logcat shell up
  pop=641 homes=1000 jobs=300 employed=300 income=450000,
  save self-check ok, renderer ready (SwiftShader). Screenshot:
  avenue gaps read as a grid; facade colours still confetti
  (curated palette written locally after this run, pending CI).
- Run 53134708063 (2a8b660): ALL SUCCESS (service coverage +
  snapshot v4 + curated palette). Logcat shell up pop=687
  homes=1000 jobs=300 employed=300 income=450000
  services=1000/1000/1000, save self-check ok, renderer
  ready (SwiftShader, frame p50 ~222 ms software rendering,
  not device evidence). Screenshot: palette muted/readable,
  city still reads as a dense slab at orbit 1500/1050;
  skyline height exaggeration + lower camera (1150/620)
  written locally after this run, pending CI.
- Run 53139608507 (6884289): ALL SUCCESS (ADR 0005 slices 1-2
  cohort bands/snapshot v7/participation + square scene grid).
  Logcat shell up pop=714 homes=1000 jobs=300 employed=300
  income=450000 services=1000/1000/1000, districts
  0:571/240/245/940 1:143/60/61/940 (unemployed now from
  age-band participation), save self-check ok, renderer
  ready (SwiftShader, not device evidence). Screenshot:
  square grid fills frame at camera 1900/1100, foreground
  roofs dominate, skyline unreadable; camera pulled to
  3400/1600 locally after this run, pending CI screenshot.
- Run 53141238925 (4c9d732): ALL SUCCESS (ADR 0005 slices
  2b-4 income-band utility weights, service tiers, immigrant
  distribution, aging + camera 3400/1600). Logcat shell up
  pop=714 homes=1000 jobs=300 employed=300 income=450000
  services=1000/1000/1000, districts 0:571/240/189/939/3
  1:143/60/41/939/3 (utility 939, worst tier 3 = full),
  save self-check ok, renderer ready (SwiftShader frame
  p50 ~226 ms, not device evidence). Screenshot: camera too
  far -- city a small flat diamond on oversized ground, no
  verticality; camera 2600/950 + x2.2 presentation heights +
  smaller ground written locally after this run, pending CI.
