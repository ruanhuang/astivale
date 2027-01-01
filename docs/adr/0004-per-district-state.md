# ADR 0004 — Per-district homes/jobs/services (design, 2027-01-01)

Status: implemented and CI-verified 2027-01-01: commit
437ff65, run 53136326556 host+android+emulator-smoke all
success (shell pop=714, save ok, renderer ready on
SwiftShader; screenshot skyline framing fixed locally after,
camera 2100/1250). Commuting-aware employment followed the
same day (local hires first, surplus hires commuters). Acceptance evidence (host):
two-district 6-month test, housed district 500 -> 2373,
unhoused 500 -> 451, serviced district 1 -> 2898; snapshot
v6 round-trip + v5/v4 migration fixtures (all eight needs
live since the same session's second unit); ctest 21/21,
ASan/UBSan sim+snapshot pass. Headless seed 42 100k ticks:
pop 2844, hash b979be5a94faa54d.

## Context

Homes, jobs and service capacity are citywide scalars in `Sim`;
only residents are per-district (cohort table). Migration utility
is therefore per-district in name only: housing vacant share and
service coverage use citywide totals, and vacant capacity is
allocated proportional to residents as a placeholder. The master
plan (11.3/11.4) needs real per-district utility so districts can
differ (a serviced centre vs an unserviced suburb).

## Decision

- Add a `DistrictState` table (SoA like cohorts): district id,
  homes, jobs, food/health/education capacity. Sorted by district
  id on every read; append order never affects results.
- Commands `kBuildHomes`, `kAddJobs` and the three service
  commands honour `Command.district` (already in command-log v2
  records; negative district fails closed / is ignored like
  `kAddResidents`). District 0 remains the founding district, so
  existing logs replay identically.
- Citywide `homes()`/`jobs()`/`services()` become derived sums,
  never stored (same rule as population).
- Monthly step per district: capacity = district homes * 3,
  housing s_k from district vacant share, service coverage vs
  district residents, employment opportunity from district jobs;
  immigration capped by district vacant capacity (no proportional
  allocation placeholder). Employment assignment stays citywide
  until commuting exists (plan Phase 4), recorded as such.
- Snapshot v5: district table payload after the cohort payload,
  hash covers it; v4/v3/v2/v1 decode by synthesising one
  district-0 row from the scalar fields and re-hashing.
- Acceptance: two-district test where only district 1 has homes
  and services (district 0 stagnates, district 1 grows),
  replay-hash equality through command codec, snapshot v5
  round-trip + v4 migration fixture, invariants fail closed on
  negative district state.

## Consequences

- Shell/headless seeding moves to district 0 explicitly; demo
  numbers will shift and are re-baselined with evidence.
- No format change to command log (district already carried).
