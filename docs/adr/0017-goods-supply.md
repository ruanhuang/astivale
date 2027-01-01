# ADR 0017: Goods supply (design)

Status: slice 1 pure core implemented locally
2027-01-02 (goods.hpp: produced 2000 milli/worker,
demand 1000 milli/resident [GT], exact inventory
accounting + shortage_milli, stock cap; property grid
in test_sim; pending CI with ADR 0016 slices 3-4).
Master plan 13.2-13.3 wants production/consumption with
~16 goods, Leontief output, damped prices and inter-
district trade. That is too much for one slice; the
narrow precursor is one aggregate goods stock per
district so jobs produce something residents consume,
and a jobs-only / homes-only split has a readable cost
beyond commuting.

Design (slices, each with acceptance tests):

- Slice 1 (pure core, done locally): goods_month(stock, produced,
  consumed) with exact inventory accounting
  stock' = stock + produced - consumed_actual,
  consumed_actual = min(demand, stock + produced),
  shortage_milli = unmet/demand (0 when demand 0),
  hostile inputs clamp, saturating stock cap [GT].
  Production/consumption rate helpers: produced =
  employed_in_district * output_per_worker [GT],
  demand = residents * goods_per_resident [GT], both
  integer per-mille rates so small districts still move.
- Slice 2 (state): goods_stock column in DistrictTable,
  monthly step after employment (production from local
  employed, consumption from residents), snapshot v16
  (AVDT row grows; v15-and-older migrate stock = 0
  after old-hash check, corrupt fails closed),
  DistrictSummary goods_stock/shortage fields, shell
  districts log appends shortage. No utility effect yet.
  Decide here: stock is district-local (no trade yet),
  founding stock 0 (first month shortage is real and
  visible in the log, not hidden by a grant).
- Slice 3 (utility wiring): shortage lowers the food
  need (or a goods term in utility) resident-weighted
  like ADR 0015/0016 penalties; A/B twin (same homes/
  jobs, jobs local vs remote with no local production)
  must show the supplied twin growing faster over
  12 months; headless re-baseline recorded.
- Slice 4 (trade, optional): surplus districts ship to
  shortage districts distance-ordered (gravity-lite,
  same ordering as commuting), freight load added to
  road congestion; only if slice 3 shows local-only
  stock makes normal zoning unplayable.

Not in scope: multiple goods, prices, firm accounts,
imports/exports, trucks as agents. Final-only unchanged;
emulator smoke stays the device gate.
