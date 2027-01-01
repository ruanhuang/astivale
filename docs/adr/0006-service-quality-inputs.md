# ADR 0006 — Service quality inputs (design, 2027-01-01)

Status: slice 1 implemented locally 2027-01-01 (derived
staffing wired into utility/migration + DistrictSummary +
shell log; host ctest 21/21, A/B utility unstaffed 366 vs
staffed 566 at equal capacity, headless seed 42 pop 2931
hash 39f46392c9b54f83; CI/emulator pending next push).
Slice 2 condition state implemented locally 2027-01-01
(per-district condition, monthly decay of built services,
maintenance commands 12-18 capped at treasury, effective
coverage x condition factor, snapshot v9 / AVDT v3 with
v8-and-older migration; CI/emulator pending next push). Service quality tiers
(0 none / 1 strained / 2 basic / 3 full / 4 surplus) are
derived from capacity vs residents and shown in
DistrictSummary + shell log, but deliberately do not feed
utility: capacity alone cannot distinguish a staffed clinic
from an empty building.

## Context

Master plan 11.3 needs s_k currently read raw service
coverage (capacity / residents, capped 1000). Two districts
with equal capacity but different staffing or building
condition read identically, so utility and migration cannot
react to under-funded services. The missing inputs are
staffing and condition; both must stay aggregate,
deterministic and integer-only like the rest of the sim.

## Decision (proposed, implement in slices)

- Slice 1 (derived staffing, no new state): each service in
  a district needs staff = capacity / kResidentsPerStaff
  [GT, per service]; staffing ratio = employed allocated to
  services / staff needed. Allocation order is fixed
  (health, education, safety, food, transport, leisure,
  green) and capped by district employed, so a jobs-poor
  district visibly under-staffs its services. Effective
  coverage = coverage * (500 + staffing_ratio/2) / 1000,
  i.e. unstaffed services still deliver half, fully staffed
  deliver full. No snapshot change; DistrictSummary gains
  staffing_milli per service, shell log appends worst
  staffing. Acceptance: exact integer math, hostile inputs
  clamp, empty district neutral, headless re-baseline
  recorded, emulator smoke green.
- Slice 2 (condition state): per-district per-service
  condition milliunits [0, 1000] in DistrictTable (snapshot
  v9 with AVDT v3 rows, v8-and-older migrate
  condition=1000; v8 was taken by the ADR 0007 budget
  state), decaying monthly by a per-service rate [GT] and
  restored by maintenance commands (types 12-18, one per
  service, amount = money budget, district honoured)
  spending from the city treasury (ADR 0007 slice 2).
  Pure decay/factor/maintenance math lives in
  `sim/condition.hpp` with exact tests. Monthly order:
  decay first, then maintenance commands already applied
  at their tick, effective coverage multiplies by
  (500 + condition/2) / 1000 like staffing. Treasury may
  go negative only via upkeep, never via maintenance:
  spend is capped at max(treasury, 0).
- Utility wiring: needs s_k read effective coverage instead
  of raw coverage only after slice 1 lands with an A/B host
  test (staffed vs unstaffed district, same capacity,
  migration diverges). Tier derivation stays capacity-based
  for HUD; add effective tier beside it rather than
  redefining the existing tier silently.

## Consequences

- Employment gains a second consumer besides income;
  commuting assignment order vs service staffing must be
  fixed in slice 1 (staffing reads employed after assignment,
  never feeds back into it within the same month).
- All rates [GT] placeholders to tune at the Phase 3
  vertical slice, recorded here when chosen.
