# ADR 0005 — Cohort age/income bands (design, 2027-01-01)

Status: design only; implementation in slices (below), each
with its own tests + CI before the next. No code yet.

## Context

Cohort rows are (district) cells today: residents/employed/
income columns, no structure. The master plan (section 11)
wants per-district socio-economic tables: 6 age groups x 4
education x 5 employment states x 5 income bands, u32 cells,
age-group totals reconciling with the demographic table.
Three queued systems wait on bands: immigrant split by
age/income distribution (11.4), per-group utility weights
w_k(group), and participation driven by age instead of the
flat 600 per mille placeholder. Commuting-aware employment
landed 2027-01-01 (local hires first, surplus hires
commuters) and already consumes per-district eligible
workers, so age-driven participation slots into it directly.

## Decision (staged, narrow first)

- Slice 1: add `age_band` (0..5) and `income_band` (0..4)
  int32 columns to CohortTable; invariants check band ranges;
  state hash covers them. Education and employment-state
  dimensions wait until a system reads them (no dead columns
  beyond these two). Founding/migrated cohorts default to
  working-age band 2, middle income band 2. Snapshot v7:
  cohort payload rows grow by the two bands; v6 and older
  decode with the defaults and re-hash, corrupt old hashes
  fail closed (same pattern as v3-v6).
- Slice 2: participation per age band (placeholder [GT]:
  bands 0-1 children 0, band 2-3 prime age 850, band 4 500,
  band 5 retired 50 per mille) replacing the flat 600 in
  employment assignment and DistrictSummary unemployment;
  utility weights w_k(income_band): low bands weight
  housing/food/safety higher, high bands weight
  education/leisure/environment higher, each set sums to
  1000 per mille so U_d stays in [0, 1000].
- Slice 3: immigrant distribution over (age, income) cells
  via largest-remainder with a placeholder distribution
  [GT] (working-age heavy), replacing the current
  resident-proportional split; emigrants leave
  proportionally per cell. Aging: monthly cohort-component
  transition moves a fixed share of each age band to the
  next (band width in months), exact conservation, births
  enter band 0, deaths concentrate in band 5.
- Acceptance per slice: invariants + property tests
  (conservation, band ranges, fail-closed), snapshot
  round-trip + migration fixture, deterministic hash
  equality across append orders, headless re-baseline with
  numbers recorded, emulator smoke green before the slice
  is called verified.

## Consequences

- Cohort row count per district grows toward 6x5=30 cells;
  bench must re-check the 8192-cohort / ~1M-pop snapshot
  size and monthly step cost after slice 1.
- Demo/headless numbers shift at slice 2 (participation);
  re-baseline, never silently.
- Command log unchanged (commands stay district-level).
