# ADR 0026: Expansion districts (design)

Status: slice 1 pure core green in CI 53251692509
(2027-01-02, incl. emulator smoke); slice 2 command
written locally, pending CI. Checked 2027-01-02: no district-creation
command exists yet -- DistrictTable rows are only the
founding 0+1, while spiral geography (ADR 0013), dynamic
scene clearing (ADR 0025) and per-district state
(ADR 0004) are ready for more rows.

Problem: the founding town caps near its 1000 homes;
without new land the growth arc (plan: few hundred ->
megacity, objectives to 1M) dead-ends at objective 1-2.

Design (slices, each with acceptance tests):

- Slice 1 (pure core, local): expansion.hpp
  expansion_quote(count, population, treasury). District
  n >= 2 unlocks at population >= 1000 * (n - 1) [GT]
  (district 2 at objective 1, then +1k each), founding
  cost 50000 * (n - 1) [GT] paid from treasury, never
  into deficit (ADR 0007 construction rule), hard cap
  64 districts (bench/snapshot sizing). Hostile inputs
  clamp; debt treasury is never affordable.
- Slice 2 (Sim command, local): CommandType kFoundDistrict = 29
  (next free id; amount unused 0, district field must
  equal the expected new id so a stale double-tap or
  replayed log fails closed instead of founding twice).
  Codec accepts 29; Sim applies only when quote eligible
  + affordable, appends an empty DistrictTable row at
  spiral_cell(id), deducts cost exactly, records
  last_expansion report (id/cost or refusal reason).
  No snapshot change: district rows already persist
  (AVDT); hash covers the new row via existing table
  hash. A/B: pop 999 refuses, pop 1000 + 50k founds
  district 2 treasury -50k exact, second identical
  command refuses (id mismatch), save/load round-trip
  keeps district 2.
- Slice 3 (player surface): 3a core local 2027-01-02 --
  PlayerTool kFoundDistrict=23 (amount must be 0),
  palette entry "New district"/"Quận mới" gated on live
  quote via set_city_state (locked below pop gate or
  unaffordable, stages district=count amount=0).
  3b shell local 2027-01-02: Kotlin palette entry 23
  (amount 0, native substitutes expected new id in JNI,
  Sim re-checks), HUD expansion line (pure
  expansion_line, host-tested) + native log on change
  for smoke evidence; scene already clears backdrop
  around new district centres (ADR 0025), verify by
  screenshot after CI.
- Slice 4 (balance evidence): headless long-run with
  scripted expansion at each unlock; record pop/treasury
  trajectory, retune [GT] thresholds/costs if land or
  money stalls growth. No new mechanics.

Not in scope: choosing the expansion location on the map
(spiral order is deterministic), district shapes/borders,
multi-city world (plan Phase 6). Final-only unchanged:
no intermediate APK to Nam.
