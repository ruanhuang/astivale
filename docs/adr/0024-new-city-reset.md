# ADR 0024: New-city reset (design)

Status: slice 1 in CI (clear_all + test, commit 07281a3);
slice 2 written locally 2027-01-02 (live-loop reset +
intent proof + two-tap palette button + smoke launch 5),
unverified until its CI/emulator run; slice 3 not yet.

Problem: the shell loads-or-founds one city forever (ADR
0014). A player who bankrupts or mis-zones a city has no
way to start over, so the Phase 3 loop (build -> grow ->
tax -> expand) has no exit. Final build needs a deliberate,
hard-to-trigger-by-accident new-city action.

Decision (slices):

- Slice 1 (save core): `SqliteStore::clear_all()` deletes
  meta + chunk rows in one transaction; after it,
  `latest_generation() == -1` and load-or-found founds a
  fresh city. Fail-closed: any SQL error rolls back and
  the old city stays readable. Test: write gen 1-2, clear,
  latest -1, write gen 1 again readable; clear on empty
  store succeeds.
- Slice 2 (shell): ORDERING CONSTRAINT found 2027-01-02:
  Kotlin reads intent extras in onCreate after
  super.onCreate, while the native android_main thread
  may already have load-or-founded the city -- a JNI
  atomic set from Kotlin races the load. The proof path
  must either read the extra natively before load-or-
  found, or apply the reset in the live loop (stop,
  clear_all, re-found, generation restarts at 1) when
  the flag lands. Intent extra `new_city=1` proof path
  first (emulator smoke: relaunch with extra founds
  generation 1 again, log `city=reset`), then palette
  entry with two-tap confirm (first tap arms, second
  within 5 s confirms; label VI/EN). Reset stops the live
  loop, clears, re-founds in-process; never deletes files
  outside the store transaction.
- Slice 3: objectives/HUD reset with the new city;
  command log restarts empty (new seed = founding seed).
  Tracker/toast reset + staged-queue clear() written with
  slice 2 locally 2027-01-02; HUD palette state (district/
  tool) intentionally kept, it is player preference.

Not in scope: multiple save slots, cloud save, undo.
