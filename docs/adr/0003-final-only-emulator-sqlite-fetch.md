# ADR 0003: Final-only delivery, emulator smoke gate, SQLite fetch

Date: 2027-01-01. Status: accepted (owner orders 16:39 + 16:41).

## Decisions

1. **Final-only delivery.** Nam does not test intermediate
   builds: no APK, install, screenshot, or soak requests until
   the final build. Development self-verifies through CI and
   the emulator gate; real-device (Galaxy A32) Vulkan/FPS/
   thermal checking happens only at final. v0.0.2, sent before
   this rule, is not recalled and needs no testing.
2. **Emulator smoke gate.** A separate x86_64 debug build
   (`-PastivaleAbi=x86_64`, never shipped) must install, launch,
   stay alive, and produce screenshot + logcat on a headless
   Android emulator in GitHub Actions (`emulator-smoke` job,
   docs/EMULATOR_GATE.md). Crash/ANR/native-shell-never-up
   fails CI. The final arm64-v8a APK is sent only when smoke
   is green on the same commit. Emulator evidence never
   substitutes for real-device GPU/thermal evidence.
3. **SQLite by pinned fetch, not committed amalgamation.**
   SQLite 3.55.0 (public domain) is downloaded in CI from
   sqlite.org by tools/fetch_sqlite.py and verified against
   the official SHA3-256(sqlite3.c) pin before extraction to
   third_party/sqlite/. Committing ~9 MB would bloat every
   full-tree push; the pin gives the same integrity guarantee.
   Save-store binding + kill-safety tests run against the real
   amalgamation in CI; Android linking/APK-size is a later unit.

## Consequences

- Phase gates that assumed owner device testing (P3 soak)
  become internal emulator/CI gates until final; their
  device-only claims stay explicitly unverified.
- CI gains an emulator job (standard ubuntu-latest, public
  repo, timeout 25 min, evidence artifact 3 days).
