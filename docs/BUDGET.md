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
  the state hash, and persist in snapshot v11 (v10/v9 migrate
  property rate 1000; v7 and older migrate treasury 0, tax
  100). The shell log line carries
  `treasury= tax_pm= prop_milli= budget_net=`; headless
  prints `treasury= tax_pm= prop_milli=`.
- Tax burden: migration utility drops by
  `income_tax_per_mille / 2 + property_milli / 20`
  milliunits [GT] (disposable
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
  `Sim::last_construction()` reports
  requested/built/queued/spent so a shortfall is visible,
  never silent. Funded units are queued and land over
  build_months (ADR 0008 slice 2), never instantly. Restored saves
  keep their saved treasury (no second grant).
- Property tax (ADR 0007 slices 4+7): player policy rate
  in milliunits per home per month (default 1000 = 1/home
  [GT], command type 19, clamped [0, 10000]), due even on
  empty homes, floored once on the citywide total.
  `BudgetMonth.property_tax` is reported separately from
  income-tax revenue. Host A/B 12 months: 10/home treasury
  1138600 pop 519 vs 0/home treasury 1018600 pop 791.
- Deficit consequences (ADR 0007 slice 5): debt interest
  5 per mille/month [GT] on a negative opening balance,
  reported as `BudgetMonth.debt_interest`; service austerity
  scales effective coverage by debt band (solvent 1000,
  debt <=100k 750, <=500k 500, beyond 250 [GT]) in needs,
  demography, effective tiers and summaries alike, reading
  the treasury at month entry. No new saved state (derived
  from treasury). A deficit twin city grows slower than a
  solvent one (host test).
- Admin overhead scale sink (slice 7x, 2027-01-02): 36 per
  resident/month [GT] above 50000 residents, zero at/below
  (founding town untouched; upkeep raises sink it). Sized
  from the megacity audit: at 1081053 residents revenue
  70.9M/month (income tax 70.4M, property levy 0.56M) vs
  upkeep 19.1M, pre-sink net +51.9M/month; 48/resident
  drove treasury down under full construction, 24 left
  +75M/cycle surplus, 36 leaves net +14.7M/month and
  treasury 148M -> 190M over paced cycles 18-24.
  `BudgetMonth.admin_overhead` reported separately; no new
  saved state (derived from population).
- Not yet: business/consumption taxes, loan principal/
  credit limits, construction queue/time.

Host evidence (placeholder rates, not balance tuning):
headless seed 42 / 100k ticks treasury 5348200, pop 2819,
hash 07fe459f7a106348 (property burden in migration,
local, CI pending).
