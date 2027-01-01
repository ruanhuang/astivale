# External migration (master plan 11.4)

Status: implemented 2027-01-01 (sessions 18:07 + 18:22 local
per-district utility), CI pending for the per-district step.
Rates are placeholders [GT], not benchmarks.

## Model

One utility gap drives both flows against the outside account, so
`total_after == total_before + immigrants - emigrants` exactly:

- emigrants ~ residents * base_out/1000 * logistic(-4 * delta)
- immigrants ~ vacant_homes * rho/1000 * logistic(+4 * delta)

`delta = U_d - U_out` in milliunits, clamped to [-1000, 1000].
Immigration scales with vacant homes, not current population, so a
new empty district still receives its first residents. Stochastic
rounding is keyed by (seed, tick, cohort/district, process), so
replays are bit-identical on every device. Logistic comes from a
fixed-point LUT (`core::logistic_fixed`, x in [-8, 8] step 0.25,
linear interpolation, never exactly 0 or 1); no libm in the sim.

## Sim wiring (per-district utility, placeholder inputs)

Migration runs per district. Utility delta =
(U_d - 500) + employment-opportunity term, where U_d is the
resident-weighted average over income bands present of
sum_k w_k(band) * s_k over the eight plan 11.3 needs
(ADR 0005 slice 2b; middle band 2 weights housing 250, food
150, health/education 125, safety/transport 100,
leisure/environment 75 per mille, low bands weight
housing/food/safety higher, high bands education/leisure/
environment higher, every set sums to 1000; empty district
uses band 2). DistrictSummary utility uses the same average. Housing s_k is live
(vacant share of capacity, 0 with no homes, scaled by
power/water coverage per ADR 0010 slice 3:
250+750*worse_coverage/1000 [GT], so unserviced vacant
homes attract fewer migrants); the other seven
needs: all seven service needs are live from capacity
coverage (capacity in residents served at full coverage,
commands kAdd*Capacity incl. leisure/safety/transport/green,
snapshot v7; coverage =
min(1000, capacity*1000/district residents), per district
since ADR 0004; empty district = 1000, no capacity = 0), the
green capacity is parks/green space for environment.
Employment opportunity (district jobs vs 60% of district
residents) maps to [-500, 500] milliunits and stands in for
the income part of utility. Employment assignment is
commuting-aware (`assign_employment_districts`): jobs hire
locally first up to each district's participation cap, surplus
jobs hire commuters from other districts proportional to their
remaining eligible workers (largest-remainder, exact
conservation assigned = min(jobs, eligible) = local +
commuters). No distance/travel-time cost yet; that lands with
mesoscopic traffic flow. Immigration is capped by each
district's own vacant capacity (district homes * 3 - district
residents); an empty district with homes gets +250 so settlers
arrive. Monthly rates: base_out 20 per mille,
rho 100 per mille of vacant capacity.

Observed host behaviour (seed 42): attractive district
(delta +1000, 20k vacant) +9,820 / -90 in a month; unattractive
(delta -1000) +180 / -4,910. Headless scenario (1000 homes,
1500 jobs) equilibrates at pop ~2,500 of 3,000 capacity instead
of pinning at the housing cap. With placeholder service
capacity 3000 each seeded, seed 42: 100k ticks pop 2931 hash
39f46392c9b54f83 (snapshot v7, bands in hash; re-baselined
2027-01-01 when age-band demography + service staffing
(ADR 0006 slice 1) landed locally: births
only from fertile bands 2/3/4 into band 0, mortality weights
concentrated in band 5; ADR 0005 slice 5). Two-district host test
(6 months): housed district 500 -> 2380, unhoused 500 -> 452;
with homes/jobs/services in district 1 it reaches 2895. A/B host test (2000 homes, 3000 jobs, 12
months): no services pop 3252, full coverage pop 3973.

## Next

- Service quality effect on utility: derived quality tiers
  landed locally 2027-01-01 (0 none / 1 strained <500 /
  2 basic / 3 full / 4 surplus >=150% capacity, per service
  in DistrictSummary with worst-tier bottleneck, shell log
  worst tier); tier does not feed utility until quality
  inputs (staffing/condition) exist.
- Age-band demography landed locally 2027-01-01 (ADR 0005
  slice 5): birth weights per mille of base rate by age band
  0/0/1000/600/50/0, death weights 200/100/300/600/1500/4000
  [GT]; newborns enter (district, band 0, parent income),
  exact accounting under housing/per-cohort caps. Rates are
  placeholders to tune at the Phase 3 vertical slice.
- Tune rates against the Phase 3 vertical slice, not before.
