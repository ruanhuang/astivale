# ADR 0013: District geography (design)

Status: slice 1 implemented locally 2027-01-01 (spiral
cells in DistrictTable + summary, snapshot v14 AVDT v5,
v13 migration by row order, duplicate cell fails closed;
pending CI). Design written 2027-01-01 after ADR 0012
land value. Districts currently have no position: commuting
is distance-free (a surplus job anywhere hires from
anywhere), land value has no centrality term, and the
renderer cannot place districts on the map. Plan hierarchy
(cell -> chunk -> sector -> city) needs a spatial anchor
per district before traffic flow or a playable map exists.

Design (slices, each with acceptance tests):

- Slice 1 (state): DistrictTable gains grid position
  (x, y in district cells, int32, default spiral placement
  by creation order so existing saves get distinct cells);
  snapshot v14 (AVDT v5) with v13-and-older migration
  assigning the same spiral; hash covers positions;
  corrupt positions (duplicate cell) fail closed. Pure
  distance core: Manhattan distance in cells, exact.
  A/B: two districts restored from a v13 fixture land on
  distinct cells, round-trip hash stable.
- Slice 2 (commute cost): commuting hires prefer nearer
  districts first (distance-ordered surplus allocation,
  exact conservation unchanged); employment access in land
  value discounts jobs by distance band [GT]. A/B: equal
  surplus jobs, nearer district hires strictly more
  commuters; total assigned unchanged.
- Slice 3 (centrality): land value gains a centrality term
  from distance to the population-weighted city centre
  [GT], derived, no snapshot change. A/B: identical twin
  districts, central one reads higher land value and pays
  higher levy at equal homes.

Not in scope: per-cell geography, roads, traffic flow
(plan Phase 4 mesoscopic), district shapes/borders.
Rates [GT] until playtest.
