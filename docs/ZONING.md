# Zoning (ADR 0009)

Player verb: zone land by use, watch development follow
demand. Aggregate per district, no per-parcel state.

- Uses: residential (homes), commercial (jobs), civic
  (services). A zoned ceiling caps built + queued capacity
  for that use in that district.
- Slice 1 (pure core, `sim/zoning.hpp`): monthly
  development closes a deterministic share of the unbuilt
  zoned gap, scaled by district utility (demand):
  80 permille of the gap at utility 1000 [GT], nothing at
  utility <= 0, at least 1 unit when gap and demand are
  positive. Exact integer accounting; never above the
  ceiling; built above the ceiling never shrinks here
  (dezone abandonment is slice 3). Hostile input fails
  closed. A/B evidence (12 months, ceilings
  10000/5000/2000): utility 900 develops 5917/2957/1181,
  utility 100 develops 914/454/178.
- Zoning cost quote (slice 2 preparatory, pure): 1/1/2
  treasury per zoned unit by use [GT], cheaper than
  building directly; unaffordable requests zone only the
  affordable whole units, exact spend, never into deficit.
- Slice 2 (not started): zone commands + ceilings in Sim
  state and snapshot v12 (AVZN payload; v11 migrates
  ceilings = built capacity), monthly development
  enqueues construction rows (ADR 0008). Direct civic
  builds remain; homes/jobs direct builds stay until
  zoning alone is proven playable.
- Slice 3 (not started): lowering a ceiling below built
  capacity marks excess for gradual abandonment, never
  instant eviction.
