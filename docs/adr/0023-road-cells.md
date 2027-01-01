# ADR 0023: Road cells (design)

Status: slice 1 pure core green in CI 2027-01-02
(commit ba23c51, run 53214242431, emulator smoke
success). Slice 2a Sim wiring written locally,
unverified until CI. Final-only unchanged.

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
- Slice 3 (presentation): road cells project as flat
  dark instances in the placement scene; drag preview
  reuses tap-preview ghost with segment cells; district
  info appends roads=cells/components.
- Slice 4 (rules): zoning claims prefer frontage cells;
  buildings without frontage develop slower [GT];
  connectivity to a district edge gates external
  migration bonus. Numbers benchmarked before wiring.

Not in scope: routing/vehicles on roads (P2 bench stays
separate), bridges, one-way, road tiers.
