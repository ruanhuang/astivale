# City budget (ADR 0007)

Monthly step, after wage income assignment:

- Income tax: `income_tax_per_mille` (default 100 = 10% [GT],
  player policy via command type 11, clamped [0, 1000]) on
  floored wage income.
- Upkeep per capacity unit per month [GT]: health 3,
  education 2, transport 2, food/leisure/safety/green 1,
  plus 1 per home and per job.
- Treasury balance saturates at +/-4e12; negative is a
  deficit, reported openly, never hidden. Upkeep is due
  even with no residents (it is charged on what is built).
- State: treasury + tax policy live in Sim, are covered by
  the state hash, and persist in snapshot v9 (v7 and older
  migrate treasury 0, tax 100). The shell log line carries
  `treasury= tax_pm= budget_net=`; headless prints
  `treasury= tax_pm=`.
- Tax burden: migration utility drops by
  `income_tax_per_mille / 2` milliunits [GT] (disposable
  income); the empty-district settler bonus is exempt.
  Host A/B, same city 12 months: 0% tax pop 2452 vs 50%
  tax pop 1836, taxed treasury higher.
- Maintenance spending: commands 12-18 restore service
  condition from the treasury, capped at max(treasury, 0)
  (ADR 0006 slice 2).
- Construction costs (ADR 0007 slice 3): a new city starts
  with a founding treasury of 500,000 [GT]. Building one
  unit costs homes 4, jobs 6, food 3, health 12, education
  8, leisure 5, safety 7, transport 9, green 2 [GT]. A
  build the treasury cannot fully fund builds only the
  affordable whole units (partial build, exact spend,
  construction never drives the treasury negative; upkeep
  still can). Demolition refunds salvage of 1/4 unit cost per actually-
  demolished unit (slice 6, floored; refund < cost so cycles
  lose money), reported in `last_construction().refund`.
  `Sim::last_construction()` reports requested/built/spent
  so a shortfall is visible, never silent. Restored saves
  keep their saved treasury (no second grant).
- Property tax (ADR 0007 slice 4): flat 1 per home per
  month [GT], due even on empty homes, no policy knob yet.
  `BudgetMonth.property_tax` is reported separately from
  income-tax revenue.
- Deficit consequences (ADR 0007 slice 5): debt interest
  5 per mille/month [GT] on a negative opening balance,
  reported as `BudgetMonth.debt_interest`; service austerity
  scales effective coverage by debt band (solvent 1000,
  debt <=100k 750, <=500k 500, beyond 250 [GT]) in needs,
  demography, effective tiers and summaries alike, reading
  the treasury at month entry. No new saved state (derived
  from treasury). A deficit twin city grows slower than a
  solvent one (host test).
- Not yet: business/consumption taxes, loan principal/
  credit limits, construction queue/time.

Host evidence (placeholder rates, not balance tuning):
headless seed 42 / 100k ticks treasury 5348950, pop 2854,
hash c90ffbcbe0b7238a (founding grant minus construction
plus property tax, population path unchanged, local, CI
pending).
