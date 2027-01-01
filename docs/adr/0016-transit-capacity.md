# ADR 0016: Transit capacity (design)

Status: slices 1-2 implemented locally 2027-01-02
(slice 1 pure mode-split core; slice 2 transit_capacity
column + command 26 + construction kind 11 cost 11 [GT]
build 5 months + upkeep 2/unit + snapshot v15 AVDT v6
164 B rows, v14 migrates transit=0, summary riders/
crowding, shell log crowding field; local ctest 21/21,
headless hash re-baselined 78556db6aa25d273; pending CI).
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
- Slice 3 (utility wiring): district commute penalty and
  summary congestion read road congestion after the split
  plus the crowding penalty, resident-weighted as in
  ADR 0015 slice 3; A/B twin (same jobs/roads, transit 0
  vs ample) must show the transit twin with lower penalty
  and faster 12-month growth; headless re-baseline
  recorded (founding town has no transit, hash may stay).
- Slice 4 (fares, optional): fare revenue per transit
  rider into the monthly budget, reported separately;
  only if slice 3 shows transit needs an economic counter-
  weight beyond construction/upkeep.

Not in scope: routes, stops, timetables, vehicles, freight.
Final-only unchanged; emulator smoke stays the device gate.
