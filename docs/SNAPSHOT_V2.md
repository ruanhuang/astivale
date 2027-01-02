# Snapshot v2 design (cohorts inside Sim)

Status: DONE; extended to v3 2027-01-01 (jobs in Sim + snapshot,
see addendum below). Original v2 wiring:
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

## Addendum: snapshot v3 (jobs)

`Sim` gains authoritative `jobs_` (available workplaces) via
command `kAddJobs` (type 3, same 20-byte command-log record;
negative amounts close workplaces, clamped like homes). Every
monthly step after demographics, `assign_employment` distributes
jobs over cohorts at 600 per-mille participation (placeholder
until age bands drive it), exact conservation; no jobs means
employed falls to 0. `state_hash` mixes jobs after homes.
Snapshot v3 header is 56 bytes (adds i64 jobs before the hash);
v2 and v1 snapshots still decode with jobs=0 and re-hash under
v3 rules, corrupt old hashes fail closed.

## Addendum: snapshot v6 (all service needs)

Snapshot v6 header is 112 bytes (adds leisure/safety/
transport/green capacity sums); district payload AVDT v2 rows
are 76 bytes (district + homes/jobs + 7 capacities). v5
decodes via the v5 table hash and re-hashes under v6; v4 and
older as before. All eight needs s_k are now live. Headless scenario now
builds 1500 jobs: seed 42, 100k ticks, pop 2706, employed 1500,
hash 113f8e1d38183c46 (local, pending CI). Cohort bench asserts
a full v3 round-trip at ~1M residents / 8192 cohorts.

## Addendum: snapshot v4 (service capacity)

Snapshot v4 header is 80 bytes (adds i64 food/health/education
service capacity before the hash; hash covers services exactly
as Sim::state_hash). v3/v2/v1 still decode with missing fields
0 and re-hash under v4; corrupt old hashes fail closed.

## Addendum: snapshot v6 (all service needs)

Snapshot v6 header is 112 bytes (adds leisure/safety/
transport/green capacity sums); district payload AVDT v2 rows
are 76 bytes (district + homes/jobs + 7 capacities). v5
decodes via the v5 table hash and re-hashes under v6; v4 and
older as before. All eight needs s_k are now live.
Service capacity is citywide until services are per-district.

## Addendum: snapshot v5 (per-district state, ADR 0004)

Snapshot v5 keeps the 80-byte header (homes/jobs/services are
derived sums, must equal district totals) and appends an AVDT
district payload after the AVCS cohort payload: 16-byte header,
44-byte rows (district + homes/jobs/food/health/education),
table hash. State hash covers seed/tick/district table/cohorts.
v4/v3/v2/v1 decode by synthesising the founding district-0 row
from the scalar fields and re-hashing under v5; corrupt old
hashes fail closed.

## Addendum: snapshot v6 (all service needs)

Snapshot v6 header is 112 bytes (adds leisure/safety/
transport/green capacity sums); district payload AVDT v2 rows
are 76 bytes (district + homes/jobs + 7 capacities). v5
decodes via the v5 table hash and re-hashes under v6; v4 and
older as before. All eight needs s_k are now live.

## Addendum: snapshot v7 (cohort bands, ADR 0005 slice 1)

Snapshot v7 keeps the 112-byte v6 header; the cohort payload
becomes AVCS v2 (36-byte rows: district, age_band 0..5,
income_band 0..4, residents, employed, income) and the state
hash covers the bands. v6 and older carry AVCS v1 rows, decode
with default bands (age 2, income 2) after verifying their
pre-band hash, and re-hash under v7; corrupt old hashes fail
closed. Cohort payload version is pinned by snapshot version.
8192-cohort bench: AVCS v2 294,936 B, full snapshot 299,936 B
(host only). Headless seed 42 / 100k ticks re-baselined:
pop 2844, hash 17319640c4d4afbf (was b979be5a94faa54d pre-band;
population unchanged, hash covers bands now).

## Addendum: snapshot v8 (city budget state, ADR 0007 slice 2)

Snapshot v8 header is 128 bytes: the v7 fields plus i64
treasury and i64 income_tax_per_mille before the state hash,
which now covers both. v7 and older decode with treasury 0
and tax 100 per mille after verifying their own hash, then
re-hash under v8; corrupt old hashes fail closed. Treasury
outside +/-4e12 or tax outside [0, 1000] fails closed.

## Addendum: snapshot v9 (service condition, ADR 0006 slice 2)

Snapshot v9 keeps the 128-byte v8 header and appends an AVDT
v3 district payload: rows grow from 76 to 132 bytes with 7 x
i64 condition milliunits (food/health/education/leisure/
safety/transport/green, each 0..1000, covered by the district
table hash and the state hash). v8 and older decode with
condition=1000 after verifying their pre-condition hashes and
re-hash under v9; corrupt old hashes fail closed. AVDT
version is pinned by snapshot version (v9 -> v3, v6-v8 -> v2,
v5 -> v1).

## Addendum: snapshot v10 (property-tax policy, ADR 0007 slice 7)

Snapshot v10 header is 136 bytes: the v9 fields plus i64
property_tax_milli_per_home before the state hash, which now
covers it. v9 and older decode with the default rate 1000
after verifying their own hash and re-hash under v10; corrupt
old hashes fail closed. A rate outside [0, 10000] fails
closed. AVDT version pinning is unchanged (v9+ -> v3).

## Addendum: snapshot v11 (construction queue, ADR 0008 slice 2)

Snapshot v11 keeps the 136-byte v10 header and appends an
AVCQ v1 construction-queue payload after AVDT: header 24
(magic, version, u32 count, u32 reserved, u64 next_id),
48-byte rows (id, district, kind, units_total, units_done,
milli_progress), u64 queue hash. The state hash covers the
queue; header sums count built capacity only, queued units
are not in the sums. v10 and older decode with an empty
queue after verifying their own hash and re-hash under
v11; corrupt queue payloads fail closed. Mid-build
save/restore continues identically (snapshot test).

## Addendum: snapshot v12-v14

v12 appends AVZN v1 zoning ceilings (ADR 0009 slice 2);
v11 and older migrate ceilings = built. v13 district rows
grow to AVDT v4 (148 B) with power/water capacity (ADR
0010 slice 2); v12 and older migrate power=water=
homes+jobs. v14 rows grow to AVDT v5 (156 B) with i32
grid_x/grid_y district cell (ADR 0013 slice 1); v13 and
older migrate spiral cells by row order. Each version
verifies its own hash before migrating and re-hashes
under v14; corrupt old hashes and duplicate grid cells
fail closed. AVDT version is pinned by snapshot version
(v14 -> v5, v13 -> v4, v9-v12 -> v3, v6-v8 -> v2,
v5 -> v1).

## Addendum: snapshot v15

v15 district rows grow to AVDT v6 (164 B) with i64
transit_capacity (ADR 0016 slice 2); v14 and older migrate
transit = 0 after verifying their own hash, then re-hash
under v15. AVDT version is pinned by snapshot version
(v15 -> v6, v14 -> v5, v13 -> v4, v9-v12 -> v3,
v6-v8 -> v2, v5 -> v1). Corrupt old hashes fail closed.

## Addendum: snapshot v16

v16 district rows grow to AVDT v7 (172 B) with i64
goods_stock milli (ADR 0017 slice 2); v15 and older
migrate stock = 0 after verifying their own hash, then
re-hash under v16. AVDT version is pinned by snapshot
version (v16 -> v7, v15 -> v6, v14 -> v5, v13 -> v4,
v9-v12 -> v3, v6-v8 -> v2, v5 -> v1). Corrupt old
hashes fail closed.

## Addendum: snapshot v17

v17 appends the AVPL v1 placement payload after AVZN and
grows AVCQ to v2 (64 B rows carrying cell_x/cell_z);
placement grid + queue cells enter the determinism hash.
v16 and older migrate an empty placement grid after
verifying their own (pre-cell queue) hash, then re-hash
under v17. AVCQ version is pinned by snapshot version
(v17 -> v2, v11-v16 -> v1). Decode cross-checks that
reserved cells are exactly the placed queue rows;
inconsistent grids fail closed.

## Addendum: snapshot v18

v18 appends the AVPB v1 placed-building registry after
AVPL and grows AVCQ to v3 (72 B rows carrying
auto_built: zoning auto-builder ownership); registry +
queue ownership enter the determinism hash (canonical
registry order, so completion order in memory and sorted
order on disk hash identically). v17 and older migrate
an empty registry after verifying their own hash, then
re-hash under v18. AVCQ version is pinned by snapshot
version (v18 -> v3, v17 -> v2, v11-v16 -> v1). Decode
cross-checks every registry rect is occupied and
non-overlapping; inconsistent registries fail closed.
Sim records an entry on placed construction completion
(player or auto) and drops it on demolish-at-cell.

## Addendum: snapshot v19

v19 appends the AVRD v1 road-cell bitmap after AVPB
(header 24: magic, version, district count, total
cells, hash; then 64 u64 words per district); roads
enter the determinism hash (words + district count).
v18 and older migrate empty roads padded to the
placement district count after verifying their own
hash (snapshot_hash_v18 for v18), then re-hash under
v19. Decode cross-checks road district count equals
the placement grid's and no road cell sits under a
building or reservation; inconsistent roads fail
closed.

## Addendum: snapshot v20

v20 appends the AVOB v1 objectives-paid payload after
AVRD (24 B: magic, version, i64 paid mark 0..7, check
hash); the paid mark enters the determinism hash
(v19 hash + paid). v19 and older migrate paid =
objectives already achieved at load (resident-weighted
utility, ADR 0020 slice 5b) after verifying their own
hash, then re-hash under v20, so no retroactive grant
is ever paid. Out-of-range or corrupt AVOB fails
closed.
