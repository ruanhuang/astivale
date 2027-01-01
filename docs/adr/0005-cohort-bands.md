# ADR 0005 — Cohort age/income bands (design, 2027-01-01)

Status: slices 1-2 pushed 2027-01-01 (commit 6884289, CI run
53139608507; host green at last check, emulator pending).
Slice 2b utility weights w_k(income_band) implemented locally
same day (each set sums to 1000, band 2 = original set;
district utility resident-weighted over bands present, wired
into migration + DistrictSummary). Slice 3 immigrant
distribution also implemented locally same day (30-cell
largest-remainder, rows created/reused, exact totals for
0/1/7/1000/12345, no duplicate cells), as was slice 4 aging
(monthly stochastic-round(residents/width), exact resident +
employed conservation, band 5 absorbing, wired before
migration/employment; headless re-baselined pop 2848 hash
76dc5908412d13c1; host ctest 21/21 + ASan/UBSan test_sim
green, CI pending next push). Remaining: births into band 0,
deaths concentrated in band 5.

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
- Slice 2: participation per age band (helper
  participation_per_mille_for_age_band + cohort_eligible_workers
  wired into commuting employment + DistrictSummary locally
  2027-01-01 (flat 600 removed; headless unchanged as jobs
  bind); placeholder [GT]:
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
  Slice 3 detail (design, 2027-01-01): age bands are
  0-4 / 5-17 / 18-34 / 35-54 / 55-69 / 70+ years (widths
  60/156/204/240/180 months, last open). Immigrant age
  shares per cent 10/15/35/25/10/5 and income shares
  20/25/30/15/10 [GT]; joint cell weight is the outer
  product, largest-remainder over the 30 cells so arrivals
  sum exactly, creating/finding the (district, age, income)
  cohort row per non-zero cell in fixed cell order.
  Acceptance: arrivals conserved exactly for counts
  0/1/7/1000, no duplicate cell rows after repeated months,
  participation/utility mix shifts are measured and the
  headless baseline re-recorded, snapshot round-trip at
  30 cells/district. Aging is a separate slice 4: monthly
  move = stochastic-round(residents / width_months) keyed
  (seed, tick, cohort), employed moves proportionally,
  exact conservation, band 5 absorbing.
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

- Slice 5 (landed locally 2027-01-01): age-band demography
  in cohort_monthly_step. Birth weights (per mille of the
  base rate) 0/0/1000/600/50/0 by band, death weights
  200/100/300/600/1500/4000 [GT]; newborns enter the
  (district, band 0, parent income) cell, rates read the
  entry table so newborns cannot die in their birth month,
  exact accounting under housing and per-cohort caps.
  Host evidence: 100k per band at base 100/100 per mille ->
  births 16500, deaths 67000, band 0 114500, band 5 60000;
  headless seed 42 100k ticks re-baselined pop 2931 hash
  17025bfa711ffc55. CI/emulator verification pending push.
