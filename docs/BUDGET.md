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
  unit costs homes 20, jobs 30, food 15, health 60, education
  40, leisure 25, safety 35, transport 45, green 10, power 40,
  water 30, transit 55 [GT] (x5 since 2027-01-02). A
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
- Property-levy share audit (slice 7z, 2027-01-02): at
  megacity scale the default 1/home levy is 7 permille of
  revenue (0.56M of 70.9M/month); even the policy cap
  10/home reaches only 73 permille while costing 500 milli
  migration-utility burden. The levy is a minor lever by
  construction; making it a main revenue leg needs a rate/
  land-value redesign [GT], not a factor tweak.
- Property-levy redesign sketch (slice 8d, 2027-01-02,
  design only, no code): the levy already carries a
  land-value factor (ADR 0012), so the minor-lever
  problem (7z) is the rate cap and the flat burden, not
  the base. Candidate: raise the policy cap 10 -> 50/home
  (megacity levy ceiling 0.56M -> ~28M/month at the
  default land mix, ~40% of revenue -- a real second
  leg beside income tax) and re-price burden from flat
  property_milli/20 (500 milli at today's cap, which
  forbids using the lever) to burden proportional to
  levy per resident vs wage income, so a high levy on a
  rich city costs less utility than the same levy on a
  poor one. Must probe before implementing: founding
  A/B at 10/25/50 per home (pop/treasury 12 months) and
  megacity paced twin at 25/home, exact asserts; reject
  if founding pop collapses at rates a new player might
  pick by accident. Shell steps must gain the new range
  in the same slice or the lever stays unreachable.
- Property-levy cap raised (slice 8e, 2027-01-02, local):
  cap 10 -> 50/home with saturating burden above
  10/home (500 + (rate-10000)/160 milli, 750 at cap;
  rates <= 10/home unchanged). Founding A/B 12 months:
  pop 487/484/484 and treasury 1040985/1142237/1310925
  at 10/25/50 per home -- no founding collapse, levy
  becomes a real second revenue leg. Shell steps gain
  10000/25000. Slice 8f pure audit: at ~560k weighted
  homes the levy is 14M/month at 25/home and 28M at
  cap, beside 70.4M income tax.
- Megacity levy twins (slices 8g-8h, 2027-01-02, local):
  paced policy cycles 18-24 at 25/home ends pop 586679 /
  utility 946 / treasury 482M (objective 7 missed,
  objective 6 clears cycle 23); at 10/home pop 664534 /
  940 / 329.7M; paced default 1/home pop 1081053 / 914 /
  190.3M. Levy is a deliberate growth-for-treasury
  trade-off at scale (migration is the growth engine,
  burden bites it), kept [GT]; HUD must surface it.
- Not yet: business/consumption taxes, loan principal/
  credit limits, construction queue/time.

Host evidence (placeholder rates, not balance tuning):
headless seed 42 / 100k ticks treasury 5348200, pop 2819,
hash 07fe459f7a106348 (property burden in migration,
local, CI pending).
- Income-scaled levy probe (slice 8w, 2027-01-02, pure,
  not wired): burden scales by reference wage income
  1500/home (rich half, poor double, cap 1000); the flat
  8l curve stays live until a play probe shows it blunt.
