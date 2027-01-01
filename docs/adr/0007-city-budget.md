# ADR 0007: City budget

Status: slices 1-2 CI-verified (run 53146268440); slice 3
(construction costs) written locally, pending CI.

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
  free, no refund. No snapshot change (treasury already
  persisted). Acceptance: exact quotes, partial/zero-
  affordable cases, demolition, hostile INT64_MAX.
- Tax burden landed with condition state (utility
  -tax_per_mille/2, A/B pop 2452 vs 1836).
- Slice 4 (property tax): flat 1/home/month [GT] in
  monthly_budget, reported separately; rate policy later.
- Later: business/consumption taxes, loans and
  interest, salvage, construction queue/time; each its own
  slice with A/B evidence.
