# ADR 0014: Shell city persistence (design)

Status: slice 1 CI-verified (commit 096922e, CI 53172775882
pending at writing); slice 2 implemented locally 2027-01-02
(city.db load-or-found + generation write in android_main,
SqliteStore::latest_generation, smoke requires city= line
with saved=1; smoke force-stops and relaunches, requiring
city=founded generation=1 then city=loaded generation=2). The Android shell still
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
  Bounded-generations part implemented locally 2027-01-02:
  SqliteStore::prune_generations(keep) + shell keeps newest
  3 after each write; month-boundary autosave waits for
  live shell ticking.

Not in scope: multiple save slots, cloud save, save UI,
migration beyond snapshot versioning already in place.
Final-only rule unchanged: persistence is verified by CI +
emulator, never by asking Nam to test intermediate builds.
