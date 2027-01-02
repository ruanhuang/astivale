# ADR 0023: Road cells (design)

Status: slices 1-4c green in CI 2027-01-02 (slice 4c
commit 014d232, run 53224326949, all jobs success incl.
emulator smoke, founding roads=111). Slice 4d pushed
05dcf00, CI 53225967452 pending at writing. Streak hunt
closed: single-instance shot clean, streaks were
density/framing; smoke debug launches 5-9 retired and
attract framing moved to 2.5 km / 0.52 rad locally.
Final-only unchanged.

Problem: buildings claim placement cells (ADR 0021/0022)
but nothing connects them; transport capacity is an
aggregate number (ADR 0015/0016). A city builder needs
visible streets the player lays, and later frontage /
connectivity rules that make layout matter.

Design: roads are cells on the same 8 m placement grid,
in their own bitmap per district, mutually exclusive
with occupied/reserved building cells.

- Slice 1 (pure core, local): RoadGrid bitmap;
  L-shaped segment (horizontal leg first) quote/add with
  atomic fail-closed against buildings/reservations and
  hostile coordinates; re-paving free, junctions allowed;
  cost quote = fresh cells x kRoadCostPerCell 2 [GT];
  remove_cell; has_frontage (4-neighbour of a footprint
  rect); component_count (4-way flood fill) for HUD
  fragmentation. Acceptance: exact fresh counts, blocked
  segment mutates nothing, frontage/components exact.
- Slice 2a (Sim wiring, local): kPaveRoad packs both
  endpoints into amount (command-log replayable),
  treasury charge per fresh cell (partial prefix when
  unaffordable, never into deficit, blocked segment
  mutates/charges nothing, report requested=-1),
  kDemolishRoad no refund, restore fail-closed on
  overlap/district mismatch. Roads deliberately NOT
  in state_hash yet: hashing before persistence would
  break v18 save reload.
- Slice 2b (persistence, local): snapshot v19 AVRD
  payload after AVPB + v18-and-older migration empty
  roads (padded to placement district count), roads
  join state_hash with snapshot_hash_v18 kept for
  migration verify; road district count always tracks
  the placement grid; decode cross-checks no road cell
  under a building/reservation.
- Slice 3a (presentation, local): road cells project as
  flat full-cell asphalt instances (seed 0xfffffffd) in
  the placement scene within the same 1024 budget, road
  hash joins the republish check, district info appends
  roads=cells/components. Slice 3b: drag preview reuses
  tap-preview ghost with segment cells + road tool in
  palette.
- Slice 3b core (local): road drag preview scene
  (amber/red segment slabs, hostile fail-closed).
- Slice 3b shell (local): PlayerTool 21/22 +
  make_road_command/push_road fail-closed mapping,
  palette Road (drag) / Demolish road (tap), drag
  preview via nativeSetRoadPreview, commit via
  nativeRoadTool; Apply button guides to map gesture.
  Unverified until CI/emulator (no scripted drag yet).
- Slice 4 (rules, local): zoning claims use
  find_frontage_anchor -- never reserve over a road
  cell (plain allocator could), frontage anchors win,
  no-road districts fall back to identical scatter.
- Slice 4b (local): road_access_factor_milli scales
  zoning demand: no streets 700 milli (never stalls),
  coverage saturates at 128 cells, connected network
  (largest component share) adds up to +150 scaled by
  coverage, cap 1150 [GT].
- Slice 4c (local): edge_connection_bonus_milli adds
  up to +40 milli migration utility when the road
  network touches the district edge, scaled by
  coverage (saturates 128 cells) and largest-component
  share; lone edge stub earns ~0 [GT].
- Slice 3c (local): scripted road drag in emulator
  smoke via road_tool/road_x0..z1 intent extras through
  the same nativeRoadTool path as touch; smoke asserts
  accepted=1 and both scripted tools applied (count=2).
- Slice 4d (local): road_reading() bundles cells/
  components/access/edge for the district info line
  (access=/edge= appended), so HUD numbers are the
  exact values zoning demand and migration apply;
  hostile district reads as no roads.

Not in scope: routing/vehicles on roads (P2 bench stays
separate), bridges, one-way, road tiers.
