# ADR 0016: Transit capacity (design)

Status: slices 1-2 pushed 2027-01-02 (5c600d1, CI
53178226860); slice 3 implemented locally same day
(road congestion after split + crowding penalty in
summary utility + Sim migration; exact penalty 91/42/53
no/ample/scarce transit; A/B twin congestion 2000 vs
1000, utility 363 vs 440, pop12 835 vs 902; headless
hash unchanged 78556db6aa25d273, founding town has no
transit; local ctest 21/21; pending CI).
Decisions recorded for slice 2: transit is not a zoned
use and has no condition column yet (like power/water);
utility wiring is slice 3.
Congestion (ADR 0015) loads every commuter onto the single
transport_capacity, so the only lever is more road capacity.
Master plan mesoscopic traffic needs a second mode before
roads/routes exist: transit that pulls a bounded share of
commuters off the road.

Design (slices, each with acceptance tests):

- Slice 1 (pure core, done locally): split_commuters
  (willing share 600 per mille [GT], transit carries at
  most its capacity, exact conservation, no transit =
  all road so current behaviour is unchanged),
  road_congestion_milli after the split,
  transit_crowding_milli, crowding penalty bounded
  [0, 50]. Integer only, hostile inputs clamp.
- Slice 2 (state): transit_capacity column in
  DistrictTable, command type 26 kAddTransitCapacity
  (+ codec), construction cost/upkeep in budget tables,
  snapshot v15 (AVDT row grows; v14-and-older migrate
  transit = 0 after old-hash check, corrupt old hash
  fails closed), DistrictSummary transit_riders /
  crowding fields, shell districts log appends crowding.
  No utility effect yet. Zoning civic split and condition
  coverage for transit decided in this slice, recorded
  here before wiring.
- Slice 3 (utility wiring, done locally): district
  commute penalty and
  summary congestion read road congestion after the split
  plus the crowding penalty, resident-weighted as in
  ADR 0015 slice 3; A/B twin (same jobs/roads, transit 0
  vs ample) must show the transit twin with lower penalty
  and faster 12-month growth; headless re-baseline
  recorded (founding town has no transit, hash may stay).
- Slice 4 (fares, done locally 2027-01-02): fare 3 per
  rider per month [GT] into the monthly budget, reported
  separately (BudgetMonth.fare_revenue, shell log fare=);
  exact 1000 riders -> 3000; twin month-one fare 750.
  A full service earns 3 vs upkeep 2 per capacity unit,
  so well-used transit roughly pays its running cost;
  empty capacity still costs. Headless hash unchanged
  (no transit in founding town).

Not in scope: routes, stops, timetables, vehicles, freight.
Final-only unchanged; emulator smoke stays the device gate.
