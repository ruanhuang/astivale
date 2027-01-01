# ADR 0008: Construction queue / build time

Status: slice 1 implemented locally 2027-01-01 (pure core
`construction.hpp`, milli-progress pacing so every row
finishes in exactly build_months, property-tested exact
conservation); slices 2-3 pending. Slice 2 must also move
the shell founding city to prebuilt restore state, since
queued founding builds would leave the demo town homeless
for its first months.

Problem: builds are instant (ADR 0007 slice 3 spends treasury
and capacity appears the same tick), so a megaproject and a
house take the same time and the player gets no pacing or
"under construction" causality to read (plan: readable
causality, zoom consistency).

Design (slices, each with acceptance tests):

- Slice 1 (pure core): `ConstructionQueue` rows
  (district, kind 0..8 as in budget.hpp, units_total,
  units_done, milli_progress) with a deterministic monthly
  advance: each row completes
  `ceil(units_total / build_months(kind))` units per month
  [GT: homes/jobs/food/green 2, leisure/education 3,
  safety/transport 4, health 6], exact integer accounting,
  rows finish and are removed in insertion order. Hostile
  rows (negative, kind out of range) fail closed. No state
  in Sim yet.
- Slice 2 (state): Sim build commands enqueue instead of
  applying instantly when amount > 0 (treasury still spent
  up front, partial-build quote unchanged; demolition stays
  instant with salvage). Completed units land in the
  district table at the monthly step before needs read
  capacity. `last_construction()` reports queued vs built.
  Snapshot v11 persists the queue (AVCQ payload, pinned by
  snapshot version; v10 migrates empty queue after verifying
  the v10 hash). Shell log appends `queued=` total.
  Acceptance: known city capacity appears over exactly
  build_months months, save/restore mid-build continues
  identically, corrupt queue payload fails closed.
- Slice 3 (cancel/refund): cancel command refunds the
  unbuilt share minus a 1/4 cancellation fee [GT], exact
  accounting; completed units stay.
- Later: construction workforce drawn from employed pool,
  material supply chains; only with A/B evidence.

Not in scope: per-building placement (aggregate tables stay
authoritative), construction visuals beyond a queued count
until the renderer reads district state.
