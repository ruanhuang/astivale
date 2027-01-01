# ADR 0014: Shell city persistence (design)

Status: design + slice 1 implemented locally 2027-01-02
(load_or_found in snapshot.hpp, pending CI). The Android shell still
builds the same founding demo town on every launch and only
probes the save path (save_probe.db self-check, ADR 0003);
no player city persists. Snapshot v14 + SQLite store are
CI-verified, so persistence is now wiring, not new format.

Design (slices, each with acceptance tests):

- Slice 1 (host-testable core): pure load-or-found decision
  over store results -- no generation -> founding city;
  valid snapshot -> restore exactly (hash equal); corrupt /
  undecodable generation -> founding city with a recorded
  fallback reason, never a crash and never a half-restored
  city. Generation choice: newest valid, else previous.
- Slice 2 (shell wiring): city.db in internal storage,
  separate from save_probe.db; on launch load-or-found,
  advance one month as today, then write the next
  generation atomically; log city=loaded/founded/fallback
  + generation + hash for emulator evidence. Smoke must
  still pass on a fresh install (founded) and the log line
  must show the persisted hash on the same commit.
- Slice 3 (autosave cadence): when the shell sim ticks
  live, save at month boundaries only, bounded generations
  kept (store prune), save failure logs and play continues.

Not in scope: multiple save slots, cloud save, save UI,
migration beyond snapshot versioning already in place.
Final-only rule unchanged: persistence is verified by CI +
emulator, never by asking Nam to test intermediate builds.
