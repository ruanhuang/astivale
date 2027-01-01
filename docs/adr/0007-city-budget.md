# ADR 0007: City budget

Status: slices 1-4 CI-verified (construction + property tax
run 53149619575, shell treasury 481900); slices 5-7 written
locally, pending CI (5-6 pushed 215d71a, run 53151335136).

Plan 13.4: taxes fund public-service wages, maintenance and
investment; player policy is a command. ADR 0006 slice 2
(service condition + maintenance spending) waits for this.

- Slice 1 (pure, no state): `monthly_budget(balance,
  total_income_raw, districts, policy)` in
  `native/sim/include/astivale/sim/budget.hpp`. Income tax
  100 per mille [GT] on floored wage income; upkeep per
  capacity unit [GT] health 3, education 2, transport 2,
  food/leisure/safety/green 1, homes/jobs 1. Balance
  saturates +/-4e12, negative = deficit reported openly.
  Broken district table fails closed. Acceptance: exact
  integer figures on a known city, hostile clamps, deficit
  and saturation cases.
- Slice 2 (state): treasury balance + tax policy in Sim,
  monthly step after income assignment, snapshot v8
  (v7 migrates balance 0, default policy), tax-rate command
  (command-log v2 record, type 11), shell log line. Only then ADR 0006
  slice 2 maintenance spending.
- Slice 3 (construction costs): founding treasury 500,000
  [GT] for a new city (restores keep saved balance); unit
  costs homes 4 / jobs 6 / food 3 / health 12 / education 8
  / leisure 5 / safety 7 / transport 9 / green 2 [GT];
  unaffordable builds partially build affordable whole
  units with exact spend and a visible shortfall report
  (`last_construction`), never into deficit; demolition
  free (salvage in slice 6). No snapshot change (treasury already
  persisted). Acceptance: exact quotes, partial/zero-
  affordable cases, demolition, hostile INT64_MAX.
- Tax burden landed with condition state (utility
  -tax_per_mille/2, A/B pop 2452 vs 1836).
- Slice 4 (property tax): flat 1/home/month [GT] in
  monthly_budget, reported separately; rate policy later.
- Slice 5 (deficit consequences): debt interest 5 per
  mille/month [GT] on negative opening balance; austerity
  factor by debt band (750/500/250) scales effective
  coverage in needs/demography/tiers/summaries, derived
  from treasury at month entry, no new saved state.
  Acceptance: exact interest, band edges, deficit twin
  grows slower (pop 1112 vs 1469 / 12 months, host).
- Slice 6 (salvage): demolition refunds 1/4 unit cost per
  actually-demolished unit, floored, in the construction
  report; over-demolition refunds only what existed.
- Slice 7 (property-tax policy): rate in milliunits/home/
  month (default 1000, clamp [0, 10000], command type 19),
  persisted in snapshot v10 (136-byte header; v9 migrates
  1000 after verifying the v9 hash), burden rate/20 in
  migration utility. Acceptance: exact rate math, clamps,
  codec round-trip, v9 migration fixture, A/B treasury up /
  population down (host: 1138600/519 vs 1018600/791).
- Later: business/consumption taxes, loan principal/credit
  limits, construction queue/time; each its own slice with
  A/B evidence.
