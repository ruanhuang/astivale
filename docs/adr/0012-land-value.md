# ADR 0012: District land value (design)

Status: slices 1-3 (pure core, derived wiring, levy)
implemented locally 2027-01-01 (value [0,2000] milli,
neutral 600, prime 1437, blighted 66; slice 2 twin
district lv 1429 serviced vs 124 bare, month-1 zoning
queued 1080 vs 95; CI pending next push). Picked after
ADR 0011 pollution: districts now differ in utility,
services, utilities and pollution, but nothing prices
location, so property tax is flat per home and zoning
development cannot prefer desirable districts. Plan 11
needs a readable desirability signal before land-value
tax or density-by-value can exist.

Design (slices, each with acceptance tests):

- Slice 1 (pure core): land value milliunits [0, 2000]
  from district utility, environment (post-pollution),
  employment access and utility factor, exact integer
  weights [GT]; hostile input fails closed. A/B: clean
  serviced district reads strictly above polluted
  unserviced twin; equal inputs read equal.
- Slice 2 (derived wiring, landed locally): DistrictSummary
  exposes land value + employment access (jobs per eligible
  worker, neutral 500 empty; derived, no snapshot change),
  shell districts log appends land value; zoning demand
  scales by 500 + value/2 milliunits [GT] after the
  utilities gate so desirable districts fill first and
  blighted ones slow but never stall. A/B twin above.
- Slice 3 (tax, landed locally): property levy per home
  scales by the same land-value band (500 + value/2
  milliunits) around the flat policy rate, floored once
  citywide, exact-accounted (1000 homes at rate 1: lv 2000
  pays 1500, lv 1000 pays 1000, lv 0 pays 500); Sim passes
  summary land values aligned to district rows, absent or
  misaligned values keep the flat levy.

Not in scope: per-cell land value, rent, household
sorting by income, speculation. Rates [GT] until
playtest.
