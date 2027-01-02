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
