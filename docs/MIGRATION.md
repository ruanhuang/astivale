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
(U_d - 500) + employment-opportunity term, where
U_d = sum_k w_k * s_k over the eight plan 11.3 needs
(housing 250, food 150, health/education 125, safety/transport
100, leisure/environment 75 per mille). Housing s_k is live
(vacant share of capacity, 0 with no homes); the other seven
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
capacity 3000 each seeded, seed 42: 100k ticks pop 2844 hash
17319640c4d4afbf (snapshot v7, bands in hash). Two-district host test
(6 months): housed district 500 -> 2373, unhoused 500 -> 451;
with homes/jobs/services in district 1 it reaches 2898. A/B host test (2000 homes, 3000 jobs, 12
months): no services pop 3249, full coverage pop 3961.

## Next

- Per-group weights w_k(group); service quality tiers
  beyond raw capacity.
- Immigrant cohort split by age/income distribution via
  largest-remainder when cohort bands land (plan 11.4,
  ADR 0005 slice 3; until then immigrants split across the
  district's cohorts proportional to residents).
- Tune rates against the Phase 3 vertical slice, not before.
