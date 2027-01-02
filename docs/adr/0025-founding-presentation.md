# ADR 0025: Founding-district presentation (design)

Status: option B chosen 2027-01-02 after taper+thinning
screenshot; slice 1 core + slice 2 shell wiring written
locally, emulator screenshot decides density/height.

Problem: the founding city is aggregate state (district 0
homes=800, jobs=240) with an empty placement grid
(occupied=0, reserved grows via zoning auto-builder).
Once the decorative city no longer covers the founding
district, the player may see mostly empty ground, the
main-street cross, and amber reserved ghosts -- honest,
but it may not read as a living town or teach placement.

Options:

- A. Seed occupied placement cells at founding matching
  part of the aggregate homes/jobs. Authoritative: seeded
  cells block player placement and join frontage/zoning
  claims, so founding layout becomes game design, and
  save/hash change. Most legible, most invasive.
- B. Presentation-only aggregate projection: derive
  deterministic low houses from district homes/jobs on
  zoned cells that are neither occupied, reserved, nor
  road, capped and shrinking as real placement grows.
  No sim/save change; risk: projected houses vanish
  under player builds and may imply ownership the sim
  does not have. Must be visually distinct (muted tint).
- C. Accept the empty founding district: the loop is
  build-from-scratch, objectives + palette teach it, and
  reserved ghosts show growth within minutes. Zero risk;
  first impression is a cleared lot, not a city.

Leaning B if the clearing screenshot reads empty, C if
roads + ghosts + backdrop already read as a town site.
A only if placement seeding is wanted as game design
for other reasons. Screenshot decides; do not implement
before that evidence.

Evidence 2027-01-02 (CI 53230873472): clearing landed but
the attract shot still reads as a roof-streak slab -- the
camera (0.52 rad, 1500 m) sits inside the decorative ring,
so foreground roofs bury the clearing; the district does
not read empty, it does not read at all. Next step is
framing, not projection: attract pitch 0.85 rad / 1800 m
written locally, screenshot decides again. B stays
unimplemented until a readable shot shows the founding
district itself looks empty.

Backdrop taper written locally 2027-01-02 (after attract
0.85/1800 push 8df2652, before its screenshot): height cap
19.2 m + 0.4 m per metre beyond the 288 m clearing edge,
floor-quantised. Host stats: 12k max 611 -> 195 m (r=735),
band averages 400-600 m: 79.7 m, 600-800 m: 71.4 m;
20k max 249.6 m. Skyline test threshold lowered 450 -> 180 m
to match the taper (placement buildings cap ~58 m, so the
backdrop still towers over the district). Screenshot of the
tapered scene decides whether option B is still needed.

Attract 0.85/1800 evidence (CI 53232321605, commit 8df2652):
reset proven (city=reset generation=1, pop back to 608),
but the attract/reset screenshots still read as a roof
carpet with the clearing as a dark patch -- density, not
just height. Backdrop thinning written locally with the
taper: ~55% of low (<=120 m) backdrop buildings flatten to
ground tiles deterministically, towers survive; host
standing outside clearing 5407/11424 (47%). Next screenshot
decides option B vs C.

Taper+thinning evidence (CI 53233910049, commit 528dca0,
all success incl. emulator): clearing now reads as a
distinct empty dark plot with faint road cross and amber
reserved ghosts; backdrop thinned but foreground still
confetti carpet. Decision: option B (district reads
empty, not as a town site). Slice 1 written locally:
make_aggregate_projection core (road-frontage first,
(homes+jobs)/4 cap 320 minus occupied+reserved, muted
seed 0xfffffffc, 2-5 floors, hostile fail-closed) +
warm founding-plot ground tint seed 8 vs dark backdrop
ground seed 7 + tests (founding 259 houses, shrink,
cap). Slice 2 next: wire into shell scene assembly per
district from DistrictSummary homes/jobs, log projected
count, emulator screenshot decides density/height.

Slice 2 written locally 2027-01-02: publish_placement
appends make_aggregate_projection per DistrictTable row
(same homes/jobs DistrictSummary reports, read directly
for the per-frame change check) after real placement +
roads inside the shared 1024 budget; homes/jobs join the
change hash so monthly growth republishes; log gains
projected= and smoke asserts projected>=100. Founding
expectation: d0 (800+240)/4-26 reserved = 234, d1
(200+60)/4 = 65, total projected=299, instances
26+111+299 = 436 before scripted tools. District 1 has
no clearing, so its projected houses sit in the backdrop
ring -- screenshot decides whether to keep, clear, or
restrict projection to cleared districts.

Slice 2 evidence (CI 53235793470, commit ac11708, all
success incl. emulator): projected=299 -> 256 as reserved
grows, founding plot reads as a muted low-house town grid;
backdrop confetti still dominates frame edges and district
1 projected houses are indistinguishable in the backdrop
ring. Response written locally 2027-01-02 (next push):
attract distance 1800 -> 1500 m (host projection corners
NDC x -0.45..0.43, y -0.32..0.94; 1300 m crops the near
corner), backdrop thinning 55% -> 65% with surviving low
footprints shrunk to 75% (cap 14.25 m; standing
4317/11424), and a district-1 clearing (spiral centre
x=512, cooler plot tint seed 9, taper measured from the
nearest playable centre; standing 4032/10920 outside both
clearings). Screenshot after push decides whether the
town now dominates. Expansion beyond district 1 still
needs dynamic base-scene regeneration on district
creation -- the static scene only clears founding
districts; queued as its own unit.

Dynamic clearing written locally 2027-01-02 (next push):
make_city_scene takes the live district id list (capped
at 64, negative ids ignored, founding district 0 warm
seed 8, later districts seed 9, taper from nearest live
centre); the renderer regenerates its base scene when
the shell publishes a changed id list, so an expansion
district clears its own plot instead of sitting buried
in backdrop towers. Host test locks district 2 clearing,
empty-list no-tint, and hostile-list safety.

Dynamic clearing pushed 2027-01-02 (commit f81a901).
Foreground desaturation written locally the same session
(next push): standing backdrop instances carry seed bit
31 (kBackdropSeedBit), player buildings clear it and
never take reserved ground seeds 7/8/9; the vertex
shader desaturates flagged instances 62% toward
grey-blue luminance and darkens them to 78%, so the
playable town keeps full palette colour and dominates
the attract frame. Host tests lock the flag on standing
backdrop and its absence on player buildings; GLSL and
screenshot verdict wait for CI/emulator.

Desaturation evidence (CI 53241964729, commit 86e7aee, all
success incl. emulator): backdrop reads muted grey-blue,
founding town tan grid distinct centre-frame; foreground
still a flat grey carpet texture and the debug HUD covers
the top-left. Next local pile: objective progress percent
(ADR 0020 slice 4) + compact HUD (12sp, lighter scrim).

Two-tone superblock ground written locally 2027-01-02
(next push): thinned backdrop tiles alternate tint seed
7/10 per 8-block superblock (avenue period) so block
structure reads instead of one flat grey carpet; shader
seed 10 lighter green-grey, player seeds now avoid
7/8/9/10. Host: tones 3386/3502 at 12k, ctest 21/21.
GLSL + screenshot verdict wait for CI/emulator.

Objective/HUD evidence (CI 53243422599, commit d2e7705,
all success incl. emulator): compact HUD no longer
dominates the top-left; founding town tan grid distinct
centre-frame; foreground still one flat grey carpet --
the two-tone superblock ground above is the response,
screenshot verdict after its push.

Avenue-edge ground written locally 2027-01-02 (next
push): flattened backdrop tiles on the block-7 flank of
each avenue gap take dark seed 11 so avenue lines draw
through the two-tone ground; one flank only (~23% of
ground tiles, 1506 at 12k; both flanks would be 44% and
swamp the tones 2650/2732). Player seeds now avoid
7/8/9/10/11. Also fixed: shader roof-darkening excluded
seed 10 (duplicate condition in height tint), which was
dimming the lighter tone. Host test_scene + ASan/UBSan
pass, boundaries 59/0. GLSL + screenshot wait for CI.

Two-tone evidence (CI 53244785330, commit 4d0e450, all
success incl. emulator; pop=608 projected=299 save ok):
checker superblocks read in the far backdrop, but the
foreground is still a dark streaky carpet -- partly the
seed-10 roof-darkening bug fixed in the avenue-edge
pile above, partly standing low roofs. Avenue-edge
seed 11 is the next response; verdict after its push.

Avenue-edge evidence (CI 53246277223, commit 9aba911,
all success incl. emulator; pop=608 objective 1 60%,
save ok, renderer ready): avenue lines now draw faintly
through the backdrop and the founding town reads tan
top-right, but the foreground bottom half is still a
dark streaky carpet of standing low roofs. Next
presentation unit: thin/flatten foreground backdrop
harder (distance-based) or raise camera pitch so less
foreground fills the frame; verdict from that screenshot.
Response written locally same session: surviving low
backdrop footprints shrink 75% -> 60% (cap 11.4 m on the
22 m pitch) so ground separates foreground blocks;
host test bound updated. Screenshot verdict after push.

Distance-graded thinning written locally 2027-01-02
(next push): low backdrop survival by distance from the
nearest district centre -- 15% within 550 m, 25% to
850 m, 35% beyond -- because the near ring is what fills
the attract foreground (CI 53246277223 bottom half dark
carpet at uniform 65% flatten). Host: near standing
224/1521 (14.7%), far 1973/5574 (35.4%), overall
3482/10920; ctest 21/21. Screenshot verdict after push.
- Attract pitch 0.85 -> 1.0 rad (local 2027-01-02):
  CI 53256784160 screenshot (near-ring survival 10%)
  still shows dark foreground streak bands below a
  readable founding town; steepen one variable, distance
  unchanged 1500 m. Screenshot verdict next CI.
- Attract pitch 1.0 -> 0.92 rad (local 2027-01-02):
  CI 53259243906 expansion screenshot at 1.0 reads
  flat/top-down, backdrop still dominates; back off
  one variable, screenshot decides.
- Slice 8j player prominence (local 2027-01-02):
  founding screenshots still read as flat grey carpet
  with player buildings indistinguishable. Occupied
  placement buildings now fill 7.2 m of the 8 m cell
  and stand 6..21 floors (min 19.2 m, above founding
  projection 2..5 floors); projection houses widen
  6.0 -> 6.8 m; preview ghost matches built footprint;
  shader pushes player facade saturation x1.25 against
  the desaturated backdrop. Host ctest 21/21, headless
  hash unchanged ddd29064b9f6f239. Screenshot verdict
  after push.
