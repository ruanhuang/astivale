# ADR 0022: Zoning auto-builder claims placement cells (design)

Status: slice 1 allocator CI-verified (commit 22a98f0,
run 53203623378); slice 2 Sim wiring written locally
2027-01-02, unverified until CI.
Final-only unchanged: no intermediate APK to Nam.

Problem: zoning development (ADR 0009 slice 2) enqueues
district-wide construction rows with no placement cell, so
zoned growth is invisible at cell level: the placement
scene (ADR 0021 slice 4) shows only what the player placed
by hand, while the aggregate city grows elsewhere. A city
builder must show zoned land filling in where the player
zoned it (readable causality, master plan).

Design: monthly zoning development claims real cells.

- Slice 1 (pure core, local): deterministic cell allocator over
  PlacementGrid. Given district, footprint and a month seed,
  return the first free anchor in a seeded scan order
  (hash of seed/district/cell, stable across devices; no
  RNG state). Fails closed (nullopt) when no rect fits;
  never mutates. Acceptance: same inputs -> same anchor on
  repeat; occupied/reserved rects never returned; full
  district -> nullopt; 2x2 anchors never cross the edge.
- Slice 2 (Sim wiring, local): monthly development claims
  anchors via slice 1 and enqueues placed one-unit rows
  (cell set, footprint reserved by ADR 0021 slice 5b),
  round-robin across homes/jobs/civic kinds so no kind
  starves the others. Cap claims per district per month
  [GT, 8 = kZoningCellClaimsPerMonth] so a huge ceiling
  cannot reserve the whole district in one month and
  starve manual placement; development units beyond the
  cap, or with no free anchor for their footprint, stay
  district-wide (unplaced) exactly as before. Placed +
  unplaced units conserve the developed total per kind.
  Claim seed = sim seed ^ month tick ^ district, so
  save/restore continues identically. Player-placed cells are never reused (grid is the
  single occupancy truth). No save-format change: snapshot
  v17 already persists queue cells + grid, and the 5b
  cross-check already validates reserved == placed rects.
  Acceptance: zoned district develops placed rows whose
  reserved cells match footprints; save/restore mid-queue
  hash-equal; manual placement on a claimed cell fails
  closed; grid-full district still develops unplaced.
- Slice 3 (presentation, local): ghosts need nothing new
  (reserved cells already project amber, 2x2 = 4
  instances); district info line appends
  cells=occupied/reserved per district
  (PlacementGrid::reserved_count, derived popcount).
  Screenshot/log decide readability.

Open questions: scan order aesthetics (seeded scatter vs
street-front growth once roads exist); whether civic
development should prefer anchors near existing occupied
cells (clustering) over scatter; dezone abandonment
(ADR 0009 slice 3) freeing auto-built cells in which order
(newest first [GT] mirrors real abandonment).
