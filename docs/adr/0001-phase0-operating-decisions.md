# ADR 0001 — Phase 0 operating decisions (2027-01-01)

- CI shader compile uses the Android NDK's bundled `glslc`; SPIR-V is
  generated in CI, never committed. No extra shader toolchain deps.
- Gradle cache disabled in CI: cache grew ~0.5 GB/run (863 MB after
  4 runs) while public-repo compute is free and cache quota is not.
  Revisit only if build time becomes the bottleneck.
- P4 save prototype validates SQLite container semantics through the
  system SQLite (Python stdlib harness) before vendoring the public
  domain amalgamation in the Phase 1 save module.
- Module include boundaries (plan 19.2) are enforced by
  `tools/check_includes.py` in CI from Phase 0, not retrofitted.
