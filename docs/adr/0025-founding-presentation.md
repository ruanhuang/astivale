# ADR 0025: Founding-district presentation (design)

Status: design written locally 2027-01-02; no code yet.
Decide after the playable-clearing screenshot (scene.hpp
clearing + attract 1500 m) lands in CI.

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
