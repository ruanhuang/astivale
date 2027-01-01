# ADR 0021: Cell-level placement (design)

Status: slices 1+2a+2b-i CI-verified (9ed510a, a1d938e,
018c7bb). Slice 2b-ii snapshot v17 + slice 3a tool cell
pushed faca071 2027-01-02, CI pending at write time.
Slice 3b + slice 4/4b pushed 9f102a5 2027-01-02, CI
pending at write time. Slice 4c renderer wiring
(placement overlay into instance buffer, refresh on
grid-hash change, smoke asserts placement scene log)
+ demolish-at-cell (tool cell on demolish, occupied
cell frees on actual demolition, free cell fails
closed) written locally, unverified until CI.
Slice 2b-i wiring: Command
cell_x/cell_z, reserve at enqueue / occupied on finish /
release on cancel, fail-closed occupied+invalid cells,
Sim placement grid + restore param. Hash + save coverage
deferred to slice 2b-ii (snapshot v17 AVPL + AVCQ v2
cell fields + hash mixes) because v16 cannot carry
placement; the shell does not expose placed builds
before 2b-ii, so no save can contain placement yet.

Today player tools apply district-wide (ADR 0018): tap
selects a district, Apply adds capacity to the whole
district. A city builder needs placement where the player
taps: the sim stays aggregate (master plan: aggregate
tables authoritative, visible buildings are projections),
so placement records intent at cell granularity and feeds
the same district capacity/construction queue.

Slices:
- Slice 1 (pure core): placement grid over the 8 m cell
  hierarchy (plan section 10): cell -> district mapping
  consistent with district_at_ground (512 m cells [GT]),
  occupancy bitmap per district chunk, fail-closed on
  out-of-range/occupied/hostile input, exact cell counts.
  No sim state change; host tests only.
- Slice 2a (done locally): AVPL v1 payload codec
  (24 B header + 512 B/district occupancy words, exact
  length/total/hash fail-closed) + from_words restore,
  ready for snapshot v17.
- Slice 2b-i (CI-verified): sim wiring below.
  Slice 2b-ii (done locally): snapshot v17 (AVPL append, AVCQ v2 cell
  fields, placement+cell in determinism hash, v16
  migration empty grid after pre-placement hash check).
  Tool application at a tapped cell: validated
  cell + tool -> construction queue entry for that
  district (existing costs/queue). One placement per cell
  [GT]: the cell is RESERVED at enqueue (second placement
  on it fails closed while queued), occupancy marked when
  construction completes, cancel/demolish frees the cell.
  Amount stays the tool unit count (capacity), the cell
  is the location marker. Snapshot v17 appends AVPL
  (slice 2a codec; empty grid migrates old saves);
  determinism hash covers occupancy + reservations.
- Slice 3: shell wiring: tap with a build tool selected
  places at the tapped cell (palette Apply stays as
  district-wide fallback), ghost/preview colour in the
  instanced scene projection, smoke intent asserts a
  placed cell log line.
- Slice 4: projection: completed placements appear as
  instances at their cells instead of the decorative
  grid, bounded by the P3 instance budget; decorative
  city remains only for the founding demo.

Slice 5a footprint core pushed 22a98f0 2027-01-02 (host +
android CI green, emulator pending at write time):
homes/jobs 1x1, services/utilities 2x2 [GT], atomic rect
reserve/complete/release/clear on PlacementGrid (anchor =
tapped cell, extends +x/+z, max 8x8, edge/overlap/hostile
fail closed with no mutation). Slice 5b (local, unverified
until CI) wires footprints into Sim reserve/complete/
cancel/demolish, size derived from persisted construction
kind so no save-format change; snapshot cross-check now
requires reserved cells == placed footprint rects (a
pre-5b placed-service save would fail closed; none was
ever sent to Nam, final-only). Ghost size follows for
free: the placement scene emits one amber instance per
reserved cell, so a 2x2 service shows a 2x2 ghost.
Tap preview (local, unverified until CI): sim thread
publishes a placement-grid snapshot; JNI nativeCanPlace
answers can_place_tool for build tools 1..12 and a blocked
tap shows BLOCKED without enqueueing. Advisory only: the
snapshot may lag one stats interval and Sim remains the
authority (fail closed, no spend). Demolish tools skip
preview (they need an occupied rect, checked in Sim).
Zoning auto-builder is ADR 0022 (development claims real
cells, manual placement keeps priority via the grid).
Final-only unchanged: no intermediate APK to Nam.

Preview ghost core (local 2027-01-02, unverified until
CI): render::make_preview_scene projects the tapped
footprint rect as 2-floor instances (above 1-floor queued
ghosts), amber seed when can_place_tool, red seed
0xfffffffe when blocked, clipped at the district edge,
empty for unknown tool/district. Shell wiring (local
2027-01-02, unverified until CI): JNI nativeSetPreview
tap state with a change counter -> sim/render loop
rebuilds merged placement+preview instances on grid-hash
or preview change (also while paused) -> Kotlin sets it
on tap pick, keeps it on BLOCKED/REJECTED, clears on
accepted commit and on tool change. Advisory only, Sim
stays the authority.
