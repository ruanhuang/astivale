# ADR 0007: City budget

Status: slice 1 CI-verified; slice 2 (state wiring) written
locally, pending CI.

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
- Later: property/business/consumption taxes, loans and
  interest, construction costs; each its own slice with
  A/B evidence. Utility must eventually read tax burden
  (plan 11: disposable income), not in slice 1/2.
