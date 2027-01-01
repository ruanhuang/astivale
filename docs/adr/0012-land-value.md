# ADR 0012: District land value (design)

Status: slice 1 pure core implemented locally
2027-01-01 (value [0,2000] milli, neutral 600, prime
1437, blighted 66; CI pending next push). Picked after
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
- Slice 2 (derived wiring): DistrictSummary exposes land
  value (derived, no snapshot change), shell districts
  log appends it; zoning development demand scales by
  land value band so desirable districts fill first.
  A/B: equal zoning, high-value district queues more
  development in month 1.
- Slice 3 (tax): property levy per home scales by land
  value band around the current flat rate, revenue
  exact-accounted; A/B treasury strictly higher in the
  high-value twin at equal homes/rate.

Not in scope: per-cell land value, rent, household
sorting by income, speculation. Rates [GT] until
playtest.
