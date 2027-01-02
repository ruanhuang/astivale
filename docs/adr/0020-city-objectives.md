# ADR 0020: City objectives (design)

Status: slices 1-2 CI-verified 2027-01-02 (run
53189229374 core, gesture/objective HUD push after);
slice 3 tracker + toast + log written locally, pending CI.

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
