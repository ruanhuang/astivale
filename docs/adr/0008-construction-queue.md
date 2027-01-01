# ADR 0008: Construction queue / build time

Status: slices 1-2 implemented 2027-01-01 (slice 1 pure
core CI-verified commit 1910439, run 53154733503 incl.
emulator; slice 2 Sim wiring + snapshot v11 AVCQ + shell
founding city as prebuilt restore state, local pending CI).
Slice 3 cancel/refund implemented locally with slice 2.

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
- Slice 2 (state, DONE locally): Sim build commands enqueue instead of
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
- Slice 3 (cancel/refund, DONE locally): command type 20
  (amount = row id) refunds the
  unbuilt share minus a 1/4 cancellation fee [GT], exact
  accounting; completed units stay.
- Later: construction workforce drawn from employed pool,
  material supply chains; only with A/B evidence.

Not in scope: per-building placement (aggregate tables stay
authoritative), construction visuals beyond a queued count
until the renderer reads district state.
