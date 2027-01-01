# ADR 0002 — Phase 1 foundations (2027-01-01)

- Logging is a fixed-size, allocation-free ring buffer in
  `native/core` (`core::LogRing`): level filter, monotonic sequence,
  dropped-entry counter so loss is never silent, truncated fixed
  fields. Platform code drains it (logcat/file/stdout); the sim never
  does I/O. No third-party logging dependency.
- Headless host runner (`tools/headless_main.cpp`,
  `astivale_headless --seed=N --ticks=N`) runs the deterministic
  scenario with no platform/render dependency and prints the state
  hash; it is a CI test so replay regressions fail the build.
- Command-log wire format v1 (`sim/command_codec.hpp`): magic,
  version, seed, count, fixed-width little-endian records. Decoding
  fails closed on truncation, bad magic/version, unknown command
  type, or trailing bytes, leaving outputs untouched. Format changes
  require a version bump, never silent reinterpretation.
- Threading uses the persistent `core::ThreadPool` (per-dispatch job
  state); spawn-per-call dispatch was measured 5-20x slower host-side
  and is not used. TSan runs in CI on core + determinism.
- Still open: vendored SQLite amalgamation for the save module
  (provenance recorded in docs/PROVENANCE.md), cross-architecture
  hash check, and all device-side performance evidence (P3 gate).
- Save container v1 (`save/container.hpp`) bundles snapshot +
  command log with a hash over the raw log bytes; single-byte
  corruption anywhere after the header fails closed (tested
  exhaustively). It is the blob the SQLite module will store.
- Host tests use `assert`, so they only bite in Debug builds (CI
  builds Debug). Local verification must use a Debug build dir;
  a Release ctest pass proves compilation only.
