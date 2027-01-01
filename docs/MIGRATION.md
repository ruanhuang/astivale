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
needs: food/health/education are live from service coverage
(capacity in residents served at full coverage, commands
kAddFood/Health/EducationCapacity, snapshot v4; coverage =
min(1000, capacity*1000/population), citywide until services
are per-district; empty city = 1000, no capacity = 0), the
remaining four stay neutral 500 until their systems exist.
Employment opportunity (jobs vs 60% participation, citywide
until workplaces are per-district) maps to [-500, 500]
milliunits and stands in for the income part of utility.
Vacant capacity (homes * 3 - population) is allocated across
districts proportional to residents, exact total (floor shares,
leftover +1 in district order); an empty city gives it all to
the founding district, and an empty city with homes gets +250
so settlers arrive. Monthly rates: base_out 20 per mille,
rho 100 per mille of vacant capacity.

Observed host behaviour (seed 42): attractive district
(delta +1000, 20k vacant) +9,820 / -90 in a month; unattractive
(delta -1000) +180 / -4,910. Headless scenario (1000 homes,
1500 jobs) equilibrates at pop ~2,500 of 3,000 capacity instead
of pinning at the housing cap. With placeholder service
capacity 3000 each seeded, seed 42: 100k ticks pop 2710 hash
e67207bfd5aaf803. A/B host test (2000 homes, 3000 jobs, 12
months): no services pop 3596, full coverage pop 4173.

## Next

- Per-district services/jobs/homes, replacing the citywide
  coverage and employment terms; live leisure/safety/
  transport/environment s_k; per-group weights w_k(group).
- Immigrant cohort split by age/income distribution via
  largest-remainder when cohort bands land (plan 11.4).
- Tune rates against the Phase 3 vertical slice, not before.
