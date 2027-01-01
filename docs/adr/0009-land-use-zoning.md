# ADR 0009: Land-use zoning (design)

Status: slices 1-3 implemented 2027-01-01 (slice 3:
dezone abandonment 50 permille of excess/month [GT],
min 1, salvage 1/4 unit cost, zoned districts only;
built 1000/500/700 vs ceilings 400/200/70 removes
30/15/31 in month 1, salvage 75 exact) (slice 2: zone
commands 21-23, ceilings in Sim + snapshot v12 AVZN,
monthly development enqueues construction; demand
600+utility_delta/2 [GT], civic split across services;
zone 10000/5000/7000 -> homes 2313/jobs 1154 in 12 months).
Slice 1 pure core:
(native/sim/include/astivale/sim/zoning.hpp; A/B 12 months
utility 900 develops 5917/2957/1181 of 10000/5000/2000
ceilings vs utility 100 develops 914/454/178; exact
accounting, queued counts against gap, hostile fails
closed). Slices 2-3 not started. Picked over
construction workforce: zoning is the core city-builder
verb the player reads (plan: readable causality), and the
aggregate district table can carry it without per-building
state. Workforce stays a later ADR with A/B evidence.

Problem: builds are direct capacity commands (homes, jobs,
services appear by decree). A city builder needs the player
to zone land and watch development follow demand, so growth
has a cause the player can read and steer.

Design (slices, each with acceptance tests):

- Slice 1 (pure core): per-district zoned capacity by use
  (residential / commercial-jobs / civic-services) as a
  ceiling on built capacity; development rate per month is
  a deterministic share of the unbuilt zoned gap, scaled by
  district utility (demand), exact integer accounting,
  never above the ceiling, hostile input fails closed.
  No Sim state yet; A/B: high-utility district develops
  strictly faster than low-utility at equal zoning.
- Slice 2 (state): zone commands (set ceiling per district
  and use, clamped, treasury cost per zoned unit [GT]
  cheaper than building), monthly development enqueues
  construction rows (ADR 0008) instead of instant capacity,
  snapshot v12 persists ceilings (AVZN payload, pinned;
  v11 migrates ceilings = built capacity so existing cities
  do not shrink). Direct build commands remain for civic
  services; homes/jobs direct builds stay until slice 3
  evidence says zoning alone is playable.
- Slice 3 (dezone/demolition interplay): lowering a ceiling
  below built capacity marks excess for gradual abandonment
  (condition-style decay, salvage on removal), never instant
  eviction; exact accounting property test.

Not in scope: per-parcel placement, mixed-use buildings,
land value simulation (utility already proxies demand),
construction workforce/materials.
