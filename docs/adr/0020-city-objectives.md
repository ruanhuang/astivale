# ADR 0020: City objectives (design)

Status: slices 1-3 CI/emulator-verified 2027-01-02;
slice 4 progress percent + compact HUD CI/emulator-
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
