# Save design (Phase 1, from P4 evidence)

## Layers

1. **Container blob** (`native/save/.../container.hpp`, done):
   snapshot + command log, hash-verified, fail-closed decode.
   Storage-agnostic; the same bytes go to a file (headless
   `--save/--load`, roundtrip-tested) or a SQLite row.
2. **SQLite store** (host-verified; Android probe written): one DB per save slot, WAL +
   synchronous=FULL, one transaction per generation covering meta
   (generation, tick, schema version) and every chunk row
   (Morton key, generation, checksum, compressed blob). P4 harness
   proved kill-safety of exactly this shape on host SQLite
   (30 SIGKILLs, every snapshot loadable); Android storage behaviour
   remains a device-gate check, not assumed.
3. **Migrations**: schema version in meta; each version bump ships a
   migration test with a fixture DB from the previous version.
   Unknown newer version fails closed with a clear error.

## SQLite vendoring checklist (before code lands)

- [x] Pin verified 2027-01-01 on official sqlite.org/changes.html:
      SQLite 3.55.0 (2026-12-07), SQLITE_SOURCE_ID
      2026-12-07 14:18:39 c63252be...e56a985, SHA3-256(sqlite3.c)
      0ec0baba5c3f7d2a1b50193495f90d4336bf218d7d10ee29af0c7dedf16d3156.
      Public domain; recorded in PROVENANCE.md.
- [x] Fetch instead of committing ~9 MB amalgamation (push-dir
      re-uploads the full tree): `tools/fetch_sqlite.py` downloads
      the pinned official zip in CI, verifies SHA3-256(sqlite3.c)
      against the pin, extracts only sqlite3.c/.h unmodified to
      `third_party/sqlite/` (fail-closed, self-tested offline).
      CMake builds it as its own target with
      `SQLITE_THREADSAFE=1`, `SQLITE_OMIT_LOAD_EXTENSION`,
      `SQLITE_DEFAULT_WAL_SYNCHRONOUS=2` (numeric FULL). Host
      save-store + SIGKILL harness run against it in CI.
- [x] Android linking written: CMake requires the fetched
      amalgamation for Android builds, links it into
      libastivale.so, and the shell runs a defensive save
      self-check at startup (write/read one generation in
      internal storage, result on overlay + logcat; emulator
      smoke fails unless it logs ok). CI verification pending
      the push that carries this; APK size delta + 16 KB
      re-check come from that same CI run.
- [ ] No network/file-format surprises: DB files are user data,
      never uploaded anywhere (offline game).

## Invariants

- A generation is all-or-nothing; readers only see committed
  generations whose chunk checksums verify.
- Snapshot hash + command-log hash verify before any state is
  restored; corruption is an error screen, never a partial load.
- Replay from command log must reproduce the snapshot hash; the
  headless roundtrip test guards this in CI.
