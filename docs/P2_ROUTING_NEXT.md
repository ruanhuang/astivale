# P2 routing: next step after the 4-ary heap (sketch, host-only)

Current evidence (Phase 0 P2): integer/CSR graph + indexed 4-ary
heap with decrease-key; host tree 2.6-2.9 ms, checksum stable,
still above the 2 ms A55-class target. Device timing is unverified
until a routing bench runs on Nam's SM-A325F/DS; host numbers only
rank designs, they never prove the device budget.

## Candidates

1. **Radix heap (integer keys)** — distances are already integer
   (fixed-point), so a radix heap gives near-O(1) amortized
   extract-min for monotone integer keys, which Dijkstra
   satisfies. Risk: bucket redistribution worst cases and memory
   churn; must keep the deterministic tie-break (node id) so the
   tree checksum matches the 4-ary heap exactly.
2. **CCH (customizable contraction hierarchies)** — master plan's
   later direction for mesoscopic traffic. Much bigger build:
   contraction order, customization per traffic state, witness
   search. Only justified when many queries share one graph
   state; premature before the vertical slice fixes query shape.
3. **Bidirectional Dijkstra on the 4-ary heap** — cheap to try,
   halves explored nodes for point-to-point queries, but the
   traffic model may need one-to-many trees, where it does not
   apply.

## Decision rule

- Implement the radix heap behind the same bench interface first;
  acceptance = identical checksum to the 4-ary heap on every bench
  graph + host time reported beside the 4-ary numbers.
- Defer CCH until Phase 3 query patterns are measured; record an
  ADR then, not now.
- No routing design is "fast enough" from host data alone: the
  A55-class claim waits for an on-device bench gate.

## First radix result (2027-01-01, host only, local)

`bench/radix_heap_bench.cpp`: lazy-reinsertion radix heap vs the
indexed 4-ary heap on a deterministic 200k-node/4-degree integer
graph. Distance checksums identical (c8ccb2cd447a97db); host
114.8 ms vs 27.1 ms per run (~4.2x, ranking only, -O2, this host).
Next: wire the radix heap into the real traffic bench graph and
compare against the P2 tree checksum before adopting; device
timing still needs an on-device gate.

## Radix in the real traffic bench (2027-01-01, host only, local)

`bench/traffic_bench.cpp` now runs the full assignment twice:
indexed 4-ary vs radix heap with composite 64-bit key
(dist<<32 | node), so extraction order and parent tie-breaks are
identical. Full-size grid (15,006 nodes, 29,767 edges): flow
checksum identical (6b8f68f435aa8235), total_flow identical;
host tree 2.875 ms (4-ary) vs 2.794 ms (radix), ranking only.
Pricing split (same session): pricing_ms_avg ~0.45 ms of the
~2.9 ms tree (~15%), so pricing does not dominate; heap +
relaxation is the bulk and radix only wins slightly on this
grid. Next P2 unit: profile relaxation vs heap ops, and try
incremental repricing (only arcs whose flow changed) as a
smaller win. Device timing still unverified.

Counters (same session): 59,534 relaxations/tree (every arc),
17,903 improvements/tree on 15,006 nodes, identical for both
heaps (asserted). Only ~2.9k re-improvements beyond first
discovery, so decrease-key/lazy-reinsertion volume is small;
heap choice is not the bottleneck at P2 size. Bigger wins, if
needed, are fewer trees (destination grouping) or incremental
repricing, both Phase 3 query-shape decisions.

## Incremental repricing (2027-01-01, host only, local)

`bench/traffic_bench.cpp` third run: reprice only arcs whose
flow changed since the last tree (assignment-touched arcs, plus
flow-carrying arcs at the per-iteration reset) instead of all
~59.5k arcs per tree. Full-size grid: flow checksum identical
(6b8f68f435aa8235), relaxations/improvements identical,
pricing_ms_avg 0.569 -> 0.064 ms/tree, tree_ms_avg 2.760 ->
2.326 ms (host ranking only, -O2 Release, this host; asserted
in the bench, quick mode in ctest). Destination grouping was
already the bench shape (one tree per destination, origins
grouped by destination). Remaining tree cost is heap +
relaxation; device timing still unverified.
