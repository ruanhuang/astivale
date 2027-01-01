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
