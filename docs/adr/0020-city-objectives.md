# ADR 0020: City objectives (design)

Status: slices 1-3 CI/emulator-verified 2027-01-02;
slice 5a grant core CI-verified 2027-01-02 (commit
fe6b813, run 53247819041); slice 5b local. Slice 4
progress percent + compact HUD CI/emulator-
verified 2027-01-02 (commit d2e7705, run 53243422599:
objective 1 at 60% founding, 76/90% as pop grows,
objective 2 at 20% past 1k; compact HUD in screenshot).

Readable goals for the player: population milestones from
1k to 1M with solvency and utility conditions, matching
the master-plan growth arc (few hundred -> megacity).
Evaluation is derived from current state, never saved, so
threshold tuning cannot break saves or determinism.

Slices:
- Slice 1 (pure core): objectives.hpp evaluate_objectives,
  exact gaps to next objective, hostile inputs clamped.
  Thresholds [GT], presentation-only (no rewards yet).
- Slice 2: HUD line (next objective + gaps) via shell
  publish, VI/EN labels in Kotlin.
- Slice 3: ObjectiveTracker (silent baseline on load,
  high-water announcements, regression never re-announces),
  native log `objective complete id=N`, Kotlin VI/EN toast
  polled via JNI; smoke asserts the objective line log.
  Treasury grant still deferred: no balance evidence yet.
Final-only unchanged: no intermediate APK to Nam.
- Slice 4: bottleneck progress permille toward the next
  objective (minimum ratio over required conditions,
  treasury solvency binary, overflow-safe clamping) shown
  as a percent in the HUD objective line. Still no grant.
- Slice 5 (design only, 2027-01-02): treasury grant on
  objective completion. Grant must be one-time and
  anti-farm, so it cannot stay derived: persist an
  objectives-paid high-water id in the next snapshot
  version (older saves migrate paid = baseline already
  achieved at load, so no retroactive grant), pay only
  when the tracker announces a genuinely new completion
  above the paid mark, then advance the mark in the
  same monthly step. Amounts [GT] scale with milestone
  population (e.g. 25 per milestone resident, capped),
  tuned against construction costs (founding treasury
  500k) before wiring; HUD toast gains "+N" only after
  the paid mark is saved. No code until the snapshot
  slice is taken as its own unit with migration tests.

- Slice 5a (local, 2027-01-02): grant pure core in
  objectives.hpp -- objective_grant_for_id (25 per
  milestone resident [GT], cap 500000 = founding
  treasury; ids 1/2/3 pay 25k/125k/250k, 4-7 capped)
  and objective_grant_due(paid, completed) (pays only
  ids above the paid mark, exact multi-id sum, mark
  never retreats, hostile marks clamp). Unit tests in
  test_sim. Nothing pays yet: slice 5b persists the
  paid mark (snapshot v20, migration baseline = already
  achieved, no retroactive grant) and pays in the Sim
  monthly step.
- Slice 5b (local, 2027-01-02): paid mark persisted in
  snapshot v20 AVOB payload (24 B, check hash, in
  state_hash); pre-v20 saves migrate paid = already
  achieved at load (resident-weighted utility reading,
  no retroactive grant, corrupt old hash fails closed).
  Sim pays monthly after the budget step via
  objective_grant_due (twin test: exactly +25000 once,
  second month 0); shell log gains objectives_paid/grant,
  headless prints objectives_paid and restores the mark
  (save-roundtrip hash identical). Headless seed42 100k:
  pop 2771 treasury 5409185 objectives_paid=1 hash
  1e882f2cbb569936 (grant included, re-baselined).
- Slice 5c (local, 2027-01-02): completion toast shows
  the grant ("+N"): nativeObjectiveToast returns packed
  id | grant<<8 (grant = objective_grant_for_id, the
  exact amount slice 5b credits once at the monthly
  step), Kotlin decodes and appends; complete log line
  gains grant=. Load baseline stays silent, so migrated
  saves never toast a grant they will not receive.
  Kotlin/JNI unverified until CI/emulator.
