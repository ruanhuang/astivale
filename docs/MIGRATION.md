# External migration (master plan 11.4)

Status: implemented locally 2027-01-01 (session 18:07), pending CI
on next push. Rates are placeholders [GT], not benchmarks.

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

## Sim wiring (placeholder utility)

Until services drive U_d, utility is employment opportunity:
jobs vs 60% participation mapped to [-500, 500] milliunits
(coverage = neutral, no jobs = -500, double coverage = +500).
An empty city with homes gets +250 so settlers arrive. Monthly
rates: base_out 20 per mille, rho 100 per mille of vacant
capacity (homes * 3 - population).

Observed host behaviour (seed 42): attractive district
(delta +1000, 20k vacant) +9,820 / -90 in a month; unattractive
(delta -1000) +180 / -4,910. Headless scenario (1000 homes,
1500 jobs) equilibrates at pop ~2,600 of 3,000 capacity instead
of pinning at the housing cap.

## Next

- Per-district utility from services/needs (plan 11.3 s_k) once
  service coverage exists; migration then runs per district.
- Immigrant cohort split by age/income distribution via
  largest-remainder when cohort bands land (plan 11.4).
- Tune rates against the Phase 3 vertical slice, not before.
