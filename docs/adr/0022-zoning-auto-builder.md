# ADR 0022: Zoning auto-builder claims placement cells (design)

Status: slices 1-3 CI-verified (slice 2/3 commit
5d26963, run 53206283393 all success incl. emulator,
loaded generation=3). Slice 4a registry core + 4b-i AVPB codec CI-verified
(commit c68d98e). Slice 4b-ii (snapshot v18 + Sim
registry wiring, AVCQ v3 auto_built) written locally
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

- Slice 4 (dezone frees auto-built cells): occupancy
  bits do not record kind, owner or completion order, so
  abandonment cannot free rects blindly without risking
  player-placed buildings. Slice 4a (pure core): a
  PlacedBuilding registry entry per completed placed row
  (district, kind, anchor, completed_tick, auto_built);
  select_abandonment picks auto-built entries of the
  district/use, newest first [GT] (ties by cell/kind,
  device-independent), capped at abandoned units;
  player entries and utilities are never selected.
  Slice 4b: persist registry (snapshot v18, migration
  from v17 = empty registry, occupied cells stay until
  demolished), record on construction completion, drop
  on demolish, free rects on abandonment; acceptance:
  dezone frees newest auto cells and only those,
  save/restore hash-equal, v17 save still loads.

Open questions: scan order aesthetics (seeded scatter vs
street-front growth once roads exist); whether civic
development should prefer anchors near existing occupied
cells (clustering) over scatter.
