# ADR 0020: City objectives (design)

Status: slice 1 pure core written locally 2027-01-02,
pending CI.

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
- Slice 3: completion toast + log evidence in smoke;
  consider treasury grant only with balance evidence.
Final-only unchanged: no intermediate APK to Nam.
