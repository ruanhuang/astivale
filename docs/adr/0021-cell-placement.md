# ADR 0021: Cell-level placement (design)

Status: slice 1 pushed 2027-01-02 in commit 9ed510a
(CI run 53192813180, host green at write time);
slice 2a AVPL codec written locally, pending CI.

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
- Slice 2b: tool application at a tapped cell: validated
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

Open questions for balance evidence, not owner gates:
footprint per tool (homes 1 cell? services 2x2?), whether
zoning ceilings or placement drives growth once both
exist (ADR 0009 development may become the auto-builder
for zoned cells the player has not placed manually).
Final-only unchanged: no intermediate APK to Nam.
