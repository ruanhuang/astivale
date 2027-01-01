# Save design (Phase 1, from P4 evidence)

## Layers

1. **Container blob** (`native/save/.../container.hpp`, done):
   snapshot + command log, hash-verified, fail-closed decode.
   Storage-agnostic; the same bytes go to a file (headless
   `--save/--load`, roundtrip-tested) or a SQLite row.
2. **SQLite store** (next): one DB per save slot, WAL +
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

- [ ] Pin an exact amalgamation release from sqlite.org; record
      version + sha256 + public-domain status in PROVENANCE.md.
      Candidate seen 2027-01-01: 3.55.0 (2026-12-07) is the latest
      release; verify the zip SHA3-256 on the official download
      page at vendoring time, do not trust secondary hashes.
- [ ] Vendor `sqlite3.c/.h` under `third_party/sqlite/` unmodified;
      compile as its own target with `-fno-exceptions` compatible
      flags, `SQLITE_THREADSAFE=1`, `SQLITE_OMIT_LOAD_EXTENSION`,
      `SQLITE_DEFAULT_WAL_SYNCHRONOUS=FULL` evaluated explicitly.
- [ ] Host kill-safety harness re-run against the vendored build
      (not only Python stdlib) in CI.
- [ ] APK size delta measured; 16 KB alignment re-checked.
- [ ] No network/file-format surprises: DB files are user data,
      never uploaded anywhere (offline game).

## Invariants

- A generation is all-or-nothing; readers only see committed
  generations whose chunk checksums verify.
- Snapshot hash + command-log hash verify before any state is
  restored; corruption is an error screen, never a partial load.
- Replay from command log must reproduce the snapshot hash; the
  headless roundtrip test guards this in CI.
