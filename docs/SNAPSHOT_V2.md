# Snapshot v2 design (cohorts inside Sim)

Status: DONE (wiring landed locally 2027-01-01, pending CI):
population derived from cohorts, monthly cohort step 11/8 per
mille housing-capped, snapshot AVSS v2 + AVCS payload, v1
migration fixture tested. Headless re-baseline seed 42:
100k ticks pop 2706 hash 6b1a1a3ee5bfad5d; 1M ticks pop 3000
(cap) hash 2773418f50f5805b.

## Decisions

1. **Population becomes derived.** `Sim::population()` returns
   `cohorts_.total_residents()`; the scalar `population_` field is
   deleted. `kAddResidents` adds to a single founding cohort
   (district 0) until district assignment commands exist; negative
   amounts clamp at zero per cohort, never below.
2. **Monthly step replaces the placeholder drift.** Every 3600
   ticks (current placeholder cadence) `cohort_monthly_step` runs
   with seed/tick-keyed stochastic rounding. Birth/death per-mille
   rates are sim constants for now (11/8, the bench values), later
   driven by services/housing. Housing capacity caps growth:
   births that would exceed `homes * 3` are not counted (exact
   accounting preserved, same rule as the cohort cap).
3. **State hash covers cohorts.** `state_hash()` mixes seed, tick,
   homes, then `cohorts_.state_hash()`. This changes every hash;
   acceptable pre-release, recorded in the wiring commit. The
   headless hash in STATE/WORKLOG is re-baselined then.
4. **Snapshot v2 format.** AVSS version 2: the v1 48-byte header
   fields (seed, tick, population, homes, hash) followed by one
   AVCS cohort payload. Population in the header is redundant and
   must equal the cohort total on decode (mismatch fails closed);
   it stays for cheap listing/inspection. Decode verifies header
   hash, cohort hash, invariants, and the population cross-check
   before constructing state.
5. **Migration.** v1 snapshots (no cohorts) decode by synthesising
   one founding cohort with `residents = population`,
   `employed = population * 3 / 5`, income 0. A migration test with
   a v1 fixture byte string ships with the wiring. Unknown
   versions fail closed (existing rule).
6. **Restore.** `Sim::restore` gains a cohort-table overload; the
   scalar overload remains only for the v1 migration path.
   Pending commands are still not snapshotted (command log
   re-enqueues future commands, existing rule).

## Acceptance for the wiring unit

- Determinism: same seed + commands, two runs, identical hash
  (existing tests) and identical cohort table after restore +
  continue (new test, mirrors the v1 snapshot test).
- Headless 100k ticks and 1M ticks run; new hash recorded.
- Cohort bench hash unchanged (bench bypasses Sim).
- Save container + SQLite store round-trip a v2 snapshot blob
  unchanged (they treat it as opaque bytes; test proves size).
