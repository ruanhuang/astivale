# ADR 0026: Expansion districts (design)

Status: slice 1 pure core green in CI 53251692509
(2027-01-02, incl. emulator smoke); slice 2 command
written locally, pending CI. Checked 2027-01-02: no district-creation
command exists yet -- DistrictTable rows are only the
founding 0+1, while spiral geography (ADR 0013), dynamic
scene clearing (ADR 0025) and per-district state
(ADR 0004) are ready for more rows.

Problem: the founding town caps near its 1000 homes;
without new land the growth arc (plan: few hundred ->
megacity, objectives to 1M) dead-ends at objective 1-2.

Design (slices, each with acceptance tests):

- Slice 1 (pure core, local): expansion.hpp
  expansion_quote(count, population, treasury). District
  n >= 2 unlocks at population >= 1000 * (n - 1) [GT]
  (district 2 at objective 1, then +1k each), founding
  cost 50000 * (n - 1) [GT] paid from treasury, never
  into deficit (ADR 0007 construction rule), hard cap
  64 districts (bench/snapshot sizing). Hostile inputs
  clamp; debt treasury is never affordable.
- Slice 2 (Sim command, local): CommandType kFoundDistrict = 29
  (next free id; amount unused 0, district field must
  equal the expected new id so a stale double-tap or
  replayed log fails closed instead of founding twice).
  Codec accepts 29; Sim applies only when quote eligible
  + affordable, appends an empty DistrictTable row at
  spiral_cell(id), deducts cost exactly, records
  last_expansion report (id/cost or refusal reason).
  No snapshot change: district rows already persist
  (AVDT); hash covers the new row via existing table
  hash. A/B: pop 999 refuses, pop 1000 + 50k founds
  district 2 treasury -50k exact, second identical
  command refuses (id mismatch), save/load round-trip
  keeps district 2.
- Slice 3 (player surface): 3a core local 2027-01-02 --
  PlayerTool kFoundDistrict=23 (amount must be 0),
  palette entry "New district"/"Quận mới" gated on live
  quote via set_city_state (locked below pop gate or
  unaffordable, stages district=count amount=0).
  3b shell local 2027-01-02: Kotlin palette entry 23
  (amount 0, native substitutes expected new id in JNI,
  Sim re-checks), HUD expansion line (pure
  expansion_line, host-tested) + native log on change
  for smoke evidence; scene already clears backdrop
  around new district centres (ADR 0025), verify by
  screenshot after CI.
- Slice 4 (balance evidence, local 2027-01-02):
  headless --expand scripted mayor (founds at unlock,
  seeds 800 homes/400 jobs/services), 360k ticks seed
  42, deterministic hash 40cfa6b9a6918486 on rerun.
  Districts 1->18 by tick 72k, pop 92k / treasury 95.6M
  at 360k; expansion never money-blocked (founding cost
  trivial vs tax income, seeding build costs dominate),
  pop gate paces ~1 district per 3600 ticks early.
  Keep [GT] thresholds; revisit cost only with real
  playtest economy. Note: build commands auto-create a
  missing district row (founding path) -- palette/JNI
  clamp targets, Sim founding still id-checked.

Not in scope: choosing the expansion location on the map
(spiral order is deterministic), district shapes/borders,
multi-city world (plan Phase 6). Final-only unchanged:
no intermediate APK to Nam.

- Palette cycle fix (local 2027-01-02): Kotlin district
  button no longer cycles a hardcoded %4; nativeDistrictCount
  exposes the live count (clamped 1..64) and a stale
  selection past the count wraps to 0. Foreground near-ring
  backdrop survival 15% -> 10% in the same pile (host near
  standing 224/1521 -> 147/1521); screenshot decides.
- District guard (local 2027-01-02): build/zone/road
  commands into an unfounded district >1 now fail
  closed (no spend, no auto-created row), closing the
  bypass around the expansion gate/cost; founding pair
  0/1 keeps auto-create for new-city seeding, and
  kAddResidents stays an internal seeding command.
  Tests: guarded district 5 spends/queues nothing;
  after founding district 2 the same build queues.
- Slice 4b (emulator proof, local 2027-01-02): smoke
  gains a fifth launch (tool 23) before the reset launch;
  startup months put pop past the 1000 gate, so founding
  must succeed end-to-end (tool accepted district=2,
  "district founded count=3", expansion line advances to
  D3/2000, screenshot). Shell logs founding outcome /
  refusal reason after tool drain instead of silence.
  Unverified until CI emulator run.
- Slice 4c (deferred founding, local 2027-01-02): JNI
  tool 23 no longer substitutes the expected id from the
  published district count (stale founding-pair default
  before load made D3+ founding right after relaunch
  stage a wrong id and get refused). It sets a pending
  flag; the sim thread stages kFoundDistrict with the
  live max_id+1 before draining, Sim re-checks quote.
  Second tap while pending rejected; reset clears it.

- Slice 4d (build in new district, local 2027-01-02):
  smoke gains a launch after founding that builds 10
  placed homes in district 2; shell logs per-district
  queued/homes after tool drain so the gate proves
  construction queued in D2, not just queue acceptance.
  Unverified until CI emulator run.

- Slice 4e (persistence fix, local 2027-01-02): CI
  53259243906 emulator failure root cause -- D2 founded
  (count=3, treasury -50000) but monthly-only saving
  lost it on force-stop; next launch loaded two
  districts and the D2 build was silently guard-refused.
  Shell now saves a new generation immediately after
  applied player tools execute (log "tool save ...
  districts=N", prune 3), and publishes district info
  for the HUD. Smoke greps tool-save districts=2/3.
  HUD also shows the selected district's info line
  (palette district; palette_district intent preselects
  D2 in smoke, grep "hud district d=2").

- Slice 5 (empty-district guidance, 2027-01-02): a founded
  district with zero residents appends a seed hint to its
  HUD district line naming what is still missing
  (hint=build-homes+jobs+services, narrowing as the player
  builds; hint=seeded-waiting-residents once all three
  exist). Pure core district_seed_hint in expansion.hpp,
  host-tested exact strings; smoke greps the D2 hint after
  the homes-only build launch. Same push: backdrop shader
  desaturation 0.62 -> 0.85 and darkening 0.78 -> 0.62,
  with height/roof lightening skipping backdrop seeds so
  the treatment is not washed back out (screenshot in CI
  decides; final-only unchanged).

- Slice 5b (queued-aware hint, 2027-01-02): pieces only in
  the construction queue read "building-..." instead of
  being re-asked as "build-...", so ordering homes in an
  empty district immediately narrows the hint to
  build-jobs+services building-homes. Shell passes the
  per-district queued breakdown (kind 0/1/2..8); host
  exact-string tests; smoke greps the narrowed hint.

- Slice 5c (seeded district fills, 2027-01-02): host test
  proves the seeded-waiting-residents promise ends --
  found D2, build 500 homes + 300 jobs + food/health/
  education + power/water through player commands, six
  months later D2 holds 480 residents (within housing
  capacity) and the seed hint clears. Same push: attract
  camera targets the founding-pair midpoint (256, 0)
  instead of the origin, so districts 0+1 centre in
  frame (NDC x -0.68..0.72 host projection) instead of
  the town sitting right and district 1 cropping at the
  edge (CI 53263146160 screenshot).

- Slice 6a (seed bundle core + house roofs, 2027-01-02):
  district_seed_bundle (pure, expansion.hpp) returns only
  the pieces the seed hint still asks for, at the slice
  5c proven amounts (500 homes / 300 jobs / 500 food,
  health, education, power, water); built or queued
  pieces are skipped and an inhabited district gets an
  all-zero bundle, so one tap can never double-order.
  Host exact-amount tests. Shell/palette wiring is slice
  6b. Same push, visual variable: projected houses
  (seed 0xfffffffc) now take the dark-roof treatment --
  their warm facade matches the tan founding plot, so at
  centred framing (CI 53264650192) they merged into the
  ground plane; screenshot decides.
- Slice 6b (seed wiring, 2027-01-02): PlayerTool 24
  kSeedDistrict (amount 0) stages a marker in
  PlayerCommandQueue; at drain it expands against the
  live district summary + queued breakdown into one
  build command per missing piece (seed_bundle_commands,
  per-piece refinement so food-built-but-no-power still
  orders power/water). Duplicate pending seed for the
  same district is rejected; inhabited/unknown districts
  expand to zero pieces. Palette entry "Seed district" /
  "Gieo quận" in native + Kotlin mirrors; shell logs
  "district seeded d=N pieces=M"; smoke seeds D2 after
  the D2-build launch and greps pieces=6 + the
  building- hint.
  First emulator run (53267796864) seeded 0 pieces:
  D2's first completed homes had pulled in 1 resident,
  and the residents>0 gate read it as inhabited. Seed
  hint/bundle now treat a district as inhabited only
  above kSeedMaxResidents=100 [GT].

- Slice 6c (seeded-D2 pacing probe, 2027-01-02): host
  test continues the slice-5c city to month 12 and then
  a second ordinary build round in D2. Seeding alone
  asymptotes below the D3 gate (D2 480 at month 6, 626
  at month 12; city pop 1573, D3 gap 427 closing only
  ~4/month, treasury already 892828 so money is not the
  pacing constraint). A second seed-sized round
  (+500 homes/+300 jobs/+500 services) carries the city
  to pop 2026 by month 18 and founding D3 then succeeds
  at the exact 100000 quote. So expansion pacing is
  build-driven, not wait-driven: the HUD expansion line
  (need pop N) is the right guidance, and no threshold
  change is made on this evidence. Treasury growth
  (~40k/month surplus at this size) is recorded as a
  balance [GT] to revisit with upkeep/goods evidence,
  not tuned here.

- Slice 6d (growth-guidance hint, 2027-01-02):
  expansion_line appends hint=<next action> for the
  four gate states (found-now / save-for-founding /
  grow-build-homes+jobs / grow-and-save); cap line
  unchanged. Affordable-but-not-eligible is the slice
  6c state (waiting asymptotes), so the HUD now says
  to build instead of only naming the pop gap. Exact-
  string host tests for all four states; emulator
  smoke greps the D3 line carrying the growth hint
  after founding D2 (treasury ~587k at that point in
  CI 53259243906-era logs, so D3 is affordable).

- Slice 6e (treasury-surplus probe, 2027-01-02, host
  test): month-12 budget of the seeded city decomposes
  as tax 45000 + property 884 + fares 0 - upkeep 5800
  - interest 0 = net 40084/month at pop 1573 (balance
  892828). Upkeep is ~13% of revenue, so the D3
  founding cost (100000) is ~2.5 months of surplus and
  a seed bundle (~17k construction) under half a
  month: after founding, money binds nothing at this
  size and expansion pacing is purely pop/build.
  Larger-city leg (seed D3, month 30): pop 2792, tax
  135000 + property 1660 - upkeep 15400 = net
  121260/month, balance 2655531. Net per resident
  rises (25.5 -> 43.4/month) and upkeep falls to ~11%
  of revenue: surplus scales faster than population,
  so money binds even less at scale. No tuning yet
  [GT]: the balance decision (raise upkeep/
  construction costs several-fold vs money as a soft
  constraint by design) is queued with this evidence;
  it touches deficit/construction tests citywide.

- Slice 6f (balance-decision probe, 2027-01-02, host
  test): on the slice-6e month-12 budget (revenue
  45884, upkeep 5800, net 40084), upkeep multipliers
  give net x2 34284, x4 22684, x6 11084, x8 -516.
  The founding town runs revenue ~46000 against
  upkeep ~12300 (shell budget_net 33700), so it flips
  negative near x4: no uniform upkeep multiplier
  binds the seeded city while keeping the founding
  town solvent. Construction is the working knob:
  the exact seed bundle costs 22300 today (under one
  month of surplus); x5 unit costs put it at ~2.8
  months of surplus, x10 at ~5.6. Decision [GT]:
  first tune step is construction unit costs x5
  (with founding-treasury/objective-grant review in
  the same slice, since grants up to 500000 would
  refill the constraint), upkeep unchanged; re-probe
  after. No tuning in this slice.
  Scope of that tune slice (inventoried 2027-01-02):
  unit-cost table in budget.hpp (salvage/cancel derive
  from it), shell founding prebuilt charge 51800 ->
  259000 (treasury ~240778 after roads, still covers
  D2 founding 50000 + x5 seed 111500), exact-spend
  tests in test_sim, objective grants reviewed against x5 costs
  (grant 1 25000 < quarter of 111500 bundle, grant 2
  125000 at pop 5000; unchanged), smoke treasury
  expectations. Snapshot format unchanged
  (costs are rules, not saved state).

- Slice 6g (x5 re-probe, 2027-01-02, host test): with
  construction costs x5 the seeded city reaches month
  12 at pop 1573, treasury 803628 (x1 was 892828; the
  89200 delta is exactly the x5 seed-bundle extra),
  month 18 pop 2026 treasury 1160223 after the second
  build round, D3 founding still succeeds at 100000,
  month 30 pop 2792 net 121260/month balance 2387931.
  Pacing unchanged (build-driven, not money-driven);
  the founding-treasury buffer, not monthly surplus,
  is what keeps money soft. No further tune until the
  playable loop is judged as a whole [GT]; grants
  reviewed in 6f stay unchanged.

- Slice 6h (shell-start playable-loop probe,
  2027-01-02, host test): exact founding city the
  shell restores (pop 500, treasury 240778 after x5
  prebuilt + roads, D0 zoning above built), idle
  player, no commands. The founding town is solvent
  from month 1 (net 31276 rising to 41998 by month
  24; the auto-builder never spends the buffer into
  debt, treasury 272054 at month 1) and reaches the
  D2 gate unaided at month 4 (pop 1011, treasury
  395540 incl. the 25000 pop-1000 grant). Idle pop
  then asymptotes (1678 at month 24, treasury
  1181489), below the D3 gate: past D2, expansion
  requires player building, not waiting -- the same
  build-driven pacing as slice 6c, now proven from
  the real start. Active leg: at month 4, founding
  D2 (50000) + full seed bundle (111500) leaves
  234040, every piece queues. Judgement [GT]: the
  first expansion decision arrives at month 4 with
  money to spare; no founding-buffer tune -- the
  soft-money design is consistent from start to
  seeded city, and the binding constraint is
  population/building throughout. Open playable-loop
  question moves to HUD guidance for months 1-4
  (what the player should do before the gate).

- Slice 6i (early-build probe, 2027-01-02, host
  test, local pile): HUD hint=grow-build-homes+jobs
  shows from month 1, but idle already gates at
  month 4 (slice 6h) -- is the hint asking for
  useless spend? Building +500 homes/+300 jobs in
  D0 at start (19000 at x5) reaches pop 1000 at
  month 2 (1035) instead of month 4, and treasury
  is higher than idle by month 4 (522160 vs
  395540) because extra residents repay the build
  in tax. The hint is honest and the months 1-4
  loop has a real decision: build to expand sooner,
  or wait and bank the surplus. No tune [GT].

- Slice 6j (full-loop probe, 2027-01-02, host
  test, local pile): shell start -> idle to D2 gate
  month 4 -> found + seed D2 -> no further builds.
  D3 gate reached at month 12 total (pop 2009,
  treasury 841250), unlike the synthetic slice-6c
  city that asymptoted below 2000: the still-
  growing founding pair supplies the difference.
  Fresh-city expansion cadence [GT]: D2 at month 4
  idle / month 2 building early (6i), D3 at month
  12 after one seed. Money never binds; the loop
  is pop-paced throughout, consistent with 6f-6h.

- Slices 6k/6l (objectives pacing + D1 role probe,
  2027-01-02, host test): full loop extended to
  month 36, no builds after the D2 seed. Objective 1
  (pop 1000) completes at month 4, exactly the D2
  gate, grant paid the same month. Objective 2
  (pop 5000, solvent) never completes: pop
  asymptotes ~2470 by month 36 and resident-weighted
  utility dilutes 865 -> 426 as the founding
  services are outgrown, dropping below objective
  3's 600 floor from month 10 -- invisible on the
  objective line while objective 2 (pop-only) is
  next. Mid-game guidance gap [GT]: the player
  needs a services-dilution signal before utility
  silently decays; queued as its own slice, no
  threshold tune from this probe. D1 (200 founding
  homes) grows 100 -> ~306 residents and holds a
  stable ~12% share: a quiet suburb, neither
  draining into D0/D2 nor booming; no D1-specific
  mechanic needed yet.
- Slice 6m (services-dilution hint, 2027-01-02):
  pure-core `utility_dilution_hint` appended to the
  HUD objective line: ` hint=build-services` when
  population >= 1000 and resident-weighted utility
  < 600 (objective 3's floor), silent for founding
  cities and healthy utility. Exact-state tests;
  shell wiring CI/emulator-verified (objective line
  log grep unchanged, hint absent at founding
  utility). No threshold tune [GT].
- Slice 6n (D3-seed continuation probe, 2027-01-02,
  host test, local pile): founding + seeding D3 at
  the month-12 gate, then no builds, still
  asymptotes at pop ~3204 by month 48 (utility 384),
  below objective 2's 5000. Each seeded district
  adds ~700 residents against +1000 pop gates, so
  expansion alone cannot pace objectives: densifying
  existing districts is the required mid-game action
  (already the grow-build-homes+jobs hint), and the
  6m dilution hint fires throughout this leg. No
  threshold tune [GT]; objective 2 timing under
  active densification is the next probe.
- Slice 6o (densification probe, 2027-01-02, host
  test, local pile): two-seed leg plus a seed-sized
  build round every 6 months rotating districts.
  Objective 2 lands at month 33 (pop 6322 by month
  48, grant 2 paid), but utility never recovers to
  600 (382 at month 48) despite the service rounds:
  the seed bundle's service ratio does not restore
  utility at scale, so the 6m build-services hint
  may not be actionable as-is. Next probe: utility
  formula components vs service capacity per
  resident, before any ratio/threshold tune [GT].
- Slice 6p (utility decomposition probe, 2027-01-02,
  host test): at densification month 48 the drag is
  not housing (485-628) or the built services
  (health/education 644-762, cap/resident ~0.75-0.90)
  but the four services the seed bundle never builds:
  leisure/safety/transport/green are exactly 0 in
  seeded D2/D3 (350 permille of utility weight), so
  doubling every built capacity still caps D2 utility
  at 448 < 600. Food is separately capped ~302-453 by
  goods shortage. Over-scaling capacity x8+ also
  backfires via staffing dilution (D0 682 at x4 ->
  495 at x8). No ratio/threshold tune [GT].
- Slice 6q (named weakest-services hint, 2027-01-02):
  DistrictSummary carries delivered needs; the HUD
  objective line now names up to three weakest
  services below 400 (e.g.
  hint=build-services:green+transport+leisure) so
  the 6m hint points at the missing four. Exact-state
  tests; shell wiring CI/emulator-verified next push.
  Seed-bundle composition (add the four?) stays a
  balance decision for a later probe.
- Slice 6r (seed bundle builds all seven services,
  2027-01-02): decision from 6p/6q -- the bundle now
  adds 500 each of leisure/safety/transport/green, so
  a one-tap seed no longer strands a district below
  the 600 utility floor by construction. Bundle cost
  111500 -> 169000 (four services 57500 at x5 costs),
  4-5 months of month-12 surplus; shell-start active
  leg still affords D2 founding + full bundle at the
  month-4 gate (395540 -> 176540 after both, exact
  host test). Seed expansion is per-piece queued-aware
  for the new services; emulator smoke expects
  pieces=10 after the scripted 10-home build. The 6q
  named hint stays for districts seeded before 6r or
  diluted later. Amounts [GT] until playtest.
- Slice 6s (full-seed utility probe, 2027-01-02, host
  test): twelve months after founding D2 at the
  month-4 gate and queueing the full 6r bundle, D2
  holds 728 residents, all four formerly-missing
  needs delivered (leisure 648, safety 659,
  transport 640, environment 547), utility 523 --
  above the 6p 448 cap but below the 600 objective
  floor (founding pair 556/570 at the same month).
  Full seeding is necessary, not sufficient: service
  density/staffing must still grow with population.
  No threshold tune [GT].
- Slice 6t (service-round probe, 2027-01-02, host
  test): one more +500 all-seven-services round in
  D2 (cost 115000, treasury 963360 after) and twelve
  months: D2 728 -> 936 residents, utility 523 ->
  669, past the 600 floor; founding pair dilutes to
  495/506 in the same year. Utility is a per-district
  treadmill: the 6q named hint plus repeat service
  rounds are the intended loop. No tune [GT].

- Slice 6u (citywide utility probe, 2027-01-02, host
  test): objective 3 reads resident-weighted citywide
  utility, not the best district. After the 6t round
  D2 sits at 669 but citywide is 557 (min 495, pop
  2656) -- one district's round cannot carry the
  objective.
- Slice 6v (rotating rounds probe, 2027-01-02, host
  test): +500 all-seven rounds in D0+D1 (230000) and
  twelve months lift citywide 557 -> 582, still below
  600. Same round, different size: D1 (350 residents)
  reaches 666, D0 (1599) only 540; D2 holds 622.
  Service rounds must scale with district population.
- Slice 6w (size-scaled round probe, 2027-01-02, host
  test): a double round (+1000 all seven, 230000) in
  D0 alone and twelve months clears the floor in
  every district (606/608/600, citywide 604, pop
  3150, treasury 3081842). Objective 3's utility leg
  is reachable well before its 10000 population leg
  with rotating size-scaled rounds; the named
  weakest-services hint (6q) plus district size is
  the guidance the player needs. No tune [GT].
- Slice 6x (idle-decay probe, 2027-01-02, host test):
  from the 6w state (pop 3150, citywide utility 604)
  24 idle months decay to pop 3008, utility 471 --
  condition decay plus dilution; standing still loses
  the 600 floor.
- Slice 6y (grow-leg probe, 2027-01-02, host test):
  homes/jobs/service rounds clear objective 2's pop
  leg (5569 at +24 months) but citywide utility
  collapses to 429. Decomposition: housing need is
  vacant-share, so full districts read ~200-285, and
  food is goods-capped ~250-330; objective 3
  (10000 pop + utility 600) is structurally
  unreachable under the current needs formula.
  Next design unit: occupancy-based housing need
  (housed share high when capacity >= residents,
  vacant share only a small bonus), then re-probe.
- Slice 6z (occupancy housing, 2027-01-02, local):
  housing_need_milli replaces vacant-share at both
  sites (summary + migration): occupancy <=50% reads
  1000, full reads 700 [GT], overcrowding decays as
  700*capacity/residents, no homes 0. Immigration is
  still capped by vacant capacity separately.
  Re-baselined probes: 6s D2 utility 523->588, 6t
  669->757, 6u citywide 557->633, 6v 582->653 (all
  districts >=600), 6w 604->659 at pop 3455, 6x idle
  decay 659->544/24mo, 6y grow leg pop 5836 utility
  482 (was 429) -- objective 3 still blocked, now by
  food goods-cap (210-292) and the power/water gate
  scaling housing (395-547), not housing itself.
  D3 gate month 12->11, objective 2 densify month
  33->31. Next: food/goods + utility-capacity legs.

- Slices 7a-7c (food/goods leg, 2027-01-02, local):
  7a decomposition of the 6y state: jobs bind in every
  district (employed == jobs, 22/16/37% of residents vs
  eligible ~50%), goods stock 0, shortage 1000, food
  halved; power/water lag homes (utility factor
  452/1000/208). 7c recalibration: goods output
  2000 -> 2400 milli/worker [GT] -- 2000 balanced at
  500 employed per mille, but age-band participation
  caps eligible at ~500 per mille, so balance was
  structurally unreachable; 2400 balances at 417 and
  surpluses at full eligible employment. Probes
  re-baselined (6s D2 588->621, 6u city 633->631,
  6w 659 pop 3458, 6x idle 544, 6y pop 5886 util 479,
  D3 gate m10, densify obj2 m30, decomp scale2 594).
  7b size-scaled round (jobs/power/water/services):
  citywide 479 -> 577 at pop 6348 (+6mo) -> 532
  (+12mo decay). Objective 3 utility leg still open:
  D2 housing via power/water, D1 services,
  maintenance/condition decay. Next: power/water
  capacity leg + maintenance pacing probe.

- Slices 7d-7e (power/water leg, 2027-01-02, local):
  7d DistrictSummary gains raw power_milli/water_milli
  coverage; the dilution hint names power/water among
  the weakest when the worst inhabited district is
  below 400 (7b state: D2 coverage 344 while the
  resident-weighted mean ~540 masks it; housing need
  already scales by worse coverage, so the shortfall
  previously read as unexplained weak housing).
  7e probe: 7b round + utilities sized to demand
  (+2000 power/water D2, +500 D0/D1) clears objective
  3's utility floor at m+6 (citywide 633, pop 6476,
  D2 housing 473 -> 918), then condition/age decay
  pulls it to 588 by m+12. Capacity legs are closed;
  maintenance/condition pacing is the remaining
  objective-3 utility leg. Next: auto-maintenance
  cost vs utility recovery probe.
  7f maintenance twin: one full maintenance round at
  m+6 (all services, all districts) holds citywide
  utility at 699 by m+12 vs 588 control, pop 7008 vs
  6697, treasury delta across the maintenance tick
  22082 against a ~9.4M treasury. Condition decay
  (services built at founding, transport -12/mo) is
  the decisive leg and cheap to fix; objective 3
  utility is reachable with sized capacity plus
  periodic maintenance. Next: maintenance hint/auto
  policy surface + objective-3 full run (10k pop).

- Slices 7g-7h (maintenance surface + objective-3
  full run, 2027-01-02, local): 7g dilution hint
  appends hint=maintain-services when worst built
  condition < 700 (factor < 850; condition never
  reads as a weak need because its factor floors at
  500), shell passes worst inhabited condition.
  7h probe: from the 7f kept state, 6-month cycles
  of full maintenance + growth round (+500 homes/
  jobs/power/water/all services D0/D2, +250 D1)
  clear objective 3 at cycle 2 (pop 11517, utility
  639) and hold >=600 through cycle 4 (14401/601);
  cycle 5 decays to 588 at pop 15715 -- fixed-size
  rounds dilute as the city grows, rounds must
  scale with size. Next: size-scaled round policy /
  HUD backdrop variable.
  7i scaled-round twin (round = pop/12 D0/D2,
  pop/24 D1, recomputed each cycle): utility holds
  >=600 through cycle 4 at pop 21460/609 (fixed:
  14401/601), objective 3 pop leg clears at cycle 1
  (10810/672); cycle 5 decays to 597 at 26801 --
  pop/12 is close but under-provisioning compounds.
  Next: HUD backdrop variable / round-size hint.
  7j objective-4 extension (12 scaled cycles): pop
  leg 50000 clears at cycle 8 (51819) but utility
  576 < 600, decaying to 565 at pop 99638 --
  pop/12 under-provisions at scale. Next: larger
  round fraction (pop/8?) or per-need sizing probe;
  HUD backdrop variable.
- Slices 7k-7l (objective-4 round sizing, 2027-01-02,
  local): 7k uniform pop/8 rounds grow far faster
  (344668 by cycle 11) but utility still slips under
  600 at cycle 5 (49427/599), asymptote ~579 -- bigger
  uniform rounds feed growth that dilutes delivered
  coverage; treasury never binds. 7l per-need sizing
  (homes/jobs paced pop/16, power/water/services
  oversized pop/6, D1 half) holds utility 819->928
  while pop grows 8494->83271; objective 4 (50000 +
  utility 600) clears at cycle 9 (55940/924). Needs
  at cycle 11 saturate ~960-985 except housing ~800
  (occupancy) and environment ~850. The utility leg
  is a pacing/sizing lesson for the player (hint
  surface next), not a formula ceiling. No tune [GT].
- Slices 7m-7n (pacing hint + objective-5 scale,
  2027-01-02, local): 7m dilution hint appends
  hint=pace-growth when housing >=700 beside weak
  named services (<400) -- the 7k/7l lesson surfaced
  to the player; shell passes resident-weighted
  housing. 7n paced policy extended six cycles:
  objective 5 (100000 + utility 650) clears at cycle
  12 (101518/930), utility saturates ~931 to pop
  272952 at cycle 17. Per-need sizing scales past
  100k; housing/environment bind, not services.
- Slice 7o (housing headroom, 2027-01-02, local):
  homes/jobs pop/12 with services pop/6 raises
  housing need to 857 and pop to 163523 by cycle 11,
  but utility 867 < paced 928 -- service dilution
  from faster growth costs more than housing gains.
  Paced pop/16 + pop/6 stands as the reference
  policy; the ~931 ceiling is not a housing cap.

- Slices 7p-7q (objective-6/7 scale + density,
  2027-01-02, local): paced policy continued cycles
  18-24 clears objective 6 (500000 + utility 650) at
  cycle 21 (600997 / 927) and objective 7 (1000000 +
  700) at cycle 24 (1081053 / 914), all in 3
  districts -- district count never gates population
  capacity. Utility eases 931 -> 914 as food dilutes
  976 -> 951 (goods shortage 0); housing ~836 and
  environment ~864 are flat ceilings (environment raw
  cap 875 at jobs == homes). Density: 470070 homes
  over 3 x 4096 placement cells = 38.25 homes/cell
  (D2 309784 homes alone), so a placed cell reads as
  a dense block and founding districts is a visible-
  grid/geography choice, not capacity. All seven
  objectives are reachable under the paced policy;
  remaining scale questions are presentation density
  tiers and food dilution pacing [GT].
- Slice 7s (food twin, 2027-01-02, local): doubling
  food capacity from cycle 17 backfires (food 931 vs
  paced 951, utility 911 vs 914 at cycle 24) -- the
  shared staffing pool dilutes across oversized
  capacity. Food easing is staffing/pacing balance,
  not capacity shortage. Slice 7r: attract distance
  1350 -> 1200 m (framing width 1.54 -> 1.72 NDC,
  lock green locally; screenshot decides in CI).
- Slice 7t (staffing hint, 2027-01-02, local): worst
  built-service staffing below 500 appends
  hint=staff-services beside build/maintain/pace legs
  (shell passes worst inhabited staffing); the 7s
  lesson -- oversized capacity dilutes the shared pool
  -- is now surfaced where utility is already diluted.
  Exact threshold/composition/silence tests.
- Slice 7u (density tiers, 2027-01-02, local):
  aggregate projection floors tier by units/cell
  (<1: 2-5 founding unchanged, 1-4: 4-9, 4-16: 8-17,
  16-64: 16-31, >=64: 24-43), so the 7q megacity
  density reads as towers instead of a village.
  Exact tier-edge + megacity-range tests.
- Slice 7v (treasury-sink audit, 2027-01-02, local):
  exact treasury asserted per paced cycle 18-24
  (363M -> 1.19B); surplus ~+214M/cycle at cycle 24
  despite full construction+maintenance funding --
  tax outruns every sink at megacity scale and late
  treasury objective legs never bind. Late-game sink
  or tax rebalance queued as [GT] design, not tuned
  blind.
- Slice 7w (sink sizing audit, 2027-01-02, local):
  megacity budget decomposition exact -- revenue
  70.9M/month (tax 70.4M, property 0.56M) vs upkeep
  19.1M (3.72x), pre-sink net +51.9M/month
  (~48/resident). Upkeep multiplier sink rejected
  (sinks founding town); per-resident admin above a
  population threshold chosen.
- Slice 7x (admin overhead sink, 2027-01-02, local):
  36/resident/month [GT] above 50000 residents wired
  into monthly budget (BudgetMonth.admin_overhead,
  no new saved state). Rate picked by trajectory:
  48 drove treasury down after cycle 15, 24 left
  +75M/cycle, 36 leaves net +14.7M/month at 1.08M
  pop and treasury 148M -> 190M cycles 18-24 under
  full build+maintenance. Founding/headless paths
  below threshold unchanged.
- Slices 7y-8b (pacing/levy/HUD, 2027-01-02, local):
  7y lean-food twin (food serve/2): food 660, utility
  869 at cycle 24 vs paced 951/914 -- with 7s
  double-food at 931/911, paced pop/6 food sizing sits
  near the staffing optimum. 7z property-levy audit:
  default levy 7 permille of megacity revenue, policy
  cap only 73 permille at 500 milli burden -- minor
  lever by construction, redesign not tweak [GT]
  (docs/BUDGET.md). 8a jobs-only twin (jobs pop/12):
  food unchanged 951, pop 1148207, utility 909 < 914 --
  jobs are a growth/revenue lever, not a service fix.
  8b policy row gains the palette bar backdrop (it
  floated transparent over the city in screenshots).
- Slice 8c (park-heavy environment lever, 2027-01-02,
  local): green past full coverage bought nothing, so
  environment capped at 875 when jobs == homes with no
  player lever. Green capacity beyond 5x residents now
  absorbs further (bonus to 250 at 8x), lifting that
  ceiling to 938; routine sizing stays on the old curve
  (founding/paced exacts unchanged, full test suite
  green). A broader surplus curve from 1x was tried and
  rejected this session: it shifted every seeded probe
  for a routine-sizing gain the staffing pool already
  prices. Housing ceiling (~836) stays occupancy-priced
  by design: building homes ahead is the lever [GT].
- Slice 8d-8e (levy redesign, 2027-01-02, local): 8d
  sketch in docs/BUDGET.md; 8e raises the property-levy
  cap 10 -> 50/home, burden saturating above 10/home
  (750 milli at cap, <=10/home exacts unchanged),
  shell steps gain 10000/25000, snapshot validation
  widened (old saves unaffected). Founding A/B: pop
  487/484/484, treasury +270k at 50/home over 12
  months -- lever usable, no accidental-collapse.
- Slice 8f-8h (megacity levy twins, 2027-01-02, local):
  8f pure audit (14M/month at 25/home, ~560k homes);
  8g/8h paced twins cycles 18-24: 25/home pop 586679 /
  utility 946 / treasury 482M, 10/home 664534 / 940 /
  329.7M, default 1081053 / 914 / 190.3M. Levy trades
  growth for treasury at scale; kept as player
  trade-off [GT]; 8i levy_burden_hint names it on the
  objective line at pop>=50000 + levy>=10/home.
- Slice 8k housing-ceiling audit [GT] (local
  2027-01-02): capacity = homes*3, paced megacity
  occupancy 76.7% reads housing 841; homes a third
  ahead lifts it to 956 (+28 utility, band-2 weight
  250), doubling hits the spacious cap 1000. Curve
  accepted as occupancy-priced; homes-ahead is the
  player lever, no redesign.
- Slice 8l levy burden curve accepted [GT] (local
  2027-01-02): extracted levy_burden_milli pure
  (1/home 50, 10/home 500, 25/home 593, 50/home cap
  750, hostile clamps); sim wiring unchanged for
  valid rates. Income-proportional variant (8d)
  stays deferred; saturating curve is the lever.
- Slice 8m-8q HUD density + contrast (local 2027-01-02):
  compact counts (exact <10000, k/M/B half-up), district
  line 127 chars at megacity scale, expansion cost 50k,
  backdrop desat 0.92 / player saturation 1.4.
- Slice 8r-8s projection variety (local 2027-01-02):
  projected houses carry bit-30 seeds with cell hash and
  varied muted warm facades (was one flat sentinel colour
  merging with the tan plot); footprint varies
  6.2..7.0 m, still below player 7.2 m; player seeds
  clear bits 31+30, backdrop sets bit 31. Presentation
  only; sim/hash unchanged. 8t darker brown projection roofs vs lighter
  player slate roofs. Shader verdict pending CI screenshot.
- Slices 8u-8v plot frame (local 2027-01-02): margin-ring
  ground tiles (inside the 288 m clearing, outside every
  512 m playable plot) take dark seed 12 so the playable
  union is framed against backdrop ground; founding
  interior alternates seed 13 per 4-block superblock so
  the tan plot has block structure under projection
  houses. Host scene test: border 177, checker 240,
  founding 243 tiles at 12k; player seeds now clear
  reserved 7..13. Presentation only; sim/hash unchanged.
  Shader verdict pending CI screenshot.
- Slice 8w income-scaled levy probe (local 2027-01-02):
  pure levy_burden_income_scaled_milli, reference wage
  1500/home reproduces the 8l curve, rich homes half,
  poor homes double capped 1000. Not wired; wiring
  waits for evidence the flat curve is too blunt.
- Slice 8x screenshot verdict (CI 53308428637,
  2027-01-02): 8r-8t varied facades compile and run on
  the emulator (shell pop=618, save ok, renderer
  ready); seed + expansion shots still read as a flat
  carpet at attract framing, HUD/policy rows readable.
  8u border + 8v checker are the next contrast lever;
  if they do not separate the playable union, camera
  framing (not more palette) is the following unit.
- Slices 8y-8aa street greenery + windows (local
  2027-01-02): 8y street trees (every 4th road cell,
  seed 14 canopy at a hash corner, founding cross 31
  trees host-locked, wired after roads in the 1024
  instance budget); 8z fragment window bands (dark grid
  per 3.2 m floor / six bays on building side faces,
  ground/tree/road/ghost excluded); 8aa later-district
  checker seed 15 (cooler alt, 207 tiles at 12k beside
  founding checker 240). Presentation only; sim/hash
  unchanged (seed42 100k pop 2575 hash ddd29064b9f6f239).
  Shader verdict pending CI screenshot.
- Slice 8ab screenshot verdict (CI 53310174384,
  2027-01-02): 8u-8x compile/run on emulator (shell
  pop=618, save ok, renderer ready, roads=111,
  projected=299); seed shot HUD/policy readable,
  checker/border visible but city still reads as a flat
  carpet -- trees + window bands are the next lever,
  camera framing after that if still flat.
- Slices 8ac-8ad camera pitch + base AO (local
  2027-01-02): attract pitch 0.92 -> 0.80 rad (~46 deg,
  one variable; framing lock width 1.73, town still
  centred) so facades/window bands show instead of a
  top-down carpet; fragment base ambient occlusion
  darkens building sides toward the ground line.
  Presentation only; sim/hash unchanged
  (seed42 100k pop 2575 hash ddd29064b9f6f239).
  Shader verdict pending CI screenshot.
- Slice 8ae screenshot verdict (CI 53311887373,
  2027-01-02): 8y-8ab compile/run on emulator (shell
  pop=618, save ok, renderer ready, trees=27,
  projected=299); seed shot HUD/policy readable but
  trees/window bands are not discernible at attract
  scale and the city still reads as a flat carpet with
  backdrop dominating the top half -- 8ac lower pitch
  (0.80 rad) + 8ad base AO are the next lever, already
  written locally.
- Slice 8af release-readiness audit (local 2027-01-02):
  manifest has no launcher icon (platform default),
  HUD/policy text is English-only in native overlay,
  values-vi added with app name only. Icon + full
  VI/EN HUD localisation are final-gate units, queued;
  minSdk 29 / targetSdk 36 / landscape / no permissions
  already match the master plan.
- Slices 8ag-8ah icon + HUD localisation (local
  2027-01-02, closing the 8af audit gaps): self-made
  adaptive launcher icon (vector skyline foreground,
  navy background, manifest icon/roundIcon; no
  third-party asset); native district/objective HUD
  labels localise VI/EN via HudLang (Kotlin passes
  device locale through nativeSetLanguage, hint keys
  stay stable English for smoke/log evidence, EN
  default byte-equal). Exact VI line tests; sim/hash
  unchanged. Icon rendering + VI overlay unverified
  until CI/emulator (emulator locale is English, so
  VI path is host-test evidence only for now).
- Slice 8ai screenshot verdict + expansion VI (local
  2027-01-02): CI 53313622214 seed shot at pitch 0.80
  shows facades slightly more than 0.92 but the city
  still reads as a flat carpet with backdrop on top;
  next visual lever is backdrop share/dimming or
  player-building outline, one variable. Expansion
  line joins 8ah localisation (VI labels, hint keys
  stable); exact-prefix test, EN default unchanged.
- Slices 8aj-8al backdrop/outline/feedback VI (local
  2027-01-02): 8aj backdrop dimming 0.62 -> 0.50 (one
  variable, 8ai verdict backdrop dominated top half);
  8ak dark parapet outline on owned-building roofs
  only (bits 31+30 clear) so player buildings separate
  from projected houses at attract distance; 8al
  palette feedback (applied/rejected/blocked, policy,
  new city, starting line) localises VI/EN like 8ah,
  logcat keys unchanged. Presentation/shell only;
  sim/hash unchanged. Shader + Kotlin compile verdict
  pending CI/emulator; VI feedback host-unverified
  (emulator locale English).
- Slice 8am startup-error localisation (local
  2027-01-02): library-load/native-call failure overlay
  is bilingual VI/EN with the exact error preserved;
  stale P3 label dropped. Shell only.
- Slice 8an palette accessibility (local 2027-01-02):
  every palette/policy button contentDescription
  mirrors its live label for TalkBack. Shell only.
- Slices 8ao-8aq accessibility (local 2027-01-02):
  8ao icon-like palette buttons (<, tool, D<n>, x<step>,
  speed/pause) carry meaningful bilingual TalkBack
  descriptions instead of their literal glyphs (Pair tag,
  since setTag(int) keys must be resource ids); 8ap every
  palette/policy button gets a 48dp minimum touch-target
  height; 8aq the clickable stats HUD gets a stable
  bilingual content description. Shell only; sim/hash
  unchanged. Kotlin compile verdict pending CI.
- Slice 8ar screenshot verdict (CI 53317159583,
  2027-01-02): 8aj-8an compile/run on emulator (shell
  pop=618, save ok, renderer ready, trees=27,
  projected=299); backdrop dimming 0.50 darkens the top
  band as intended, roof parapet outline is not
  discernible at attract scale, city still reads as a
  flat carpet. Next visual lever is camera framing/share
  (one variable), not more palette/outline work.
- Slice 8as attract distance (local 2027-01-02):
  kAttractDistance 1200 -> 1100 m, one variable after
  the 8ar verdict (flat carpet, backdrop top band).
  Host framing width 1.73 -> 1.88 NDC, founding-pair
  corners x -0.90..0.98 still in frame (1050 m would
  crop to 1.03, rejected); framing lock raised to
  width >= 1.80. Shared constant, so attract orbit,
  fixed shot and player seed move together (no first-
  gesture jump). Presentation only; sim/hash unchanged.
  Screenshot verdict pending CI/emulator.
- Slice 8at haptic feedback (local 2027-01-02):
  palette/policy apply gives a light tap, rejection a
  long press, objective completion a tap, via View
  haptics (no VIBRATE permission, honours the system
  touch-feedback setting, constants valid at minSdk
  29). Shell only; compile verdict pending CI, feel
  unverifiable on emulator/device until final.
- Slice 8au screenshot verdict (CI 53318886372,
  2027-01-02): 8ao-8aq compile/run on emulator (shell
  pop=618, save ok, renderer ready, trees=27,
  projected=299); seed shot HUD/policy readable, 48dp
  palette rows visibly taller, city still flat carpet
  with backdrop top band -- 8as distance 1100 m is
  the next lever, already written locally. TalkBack
  descriptions host-unverified (no screen reader on
  emulator).
- Slice 8av in-game help (local 2027-01-02): ? button in
  the policy row toggles a bilingual how-to-play overlay
  (gestures, build flow, roads/districts, speed/tax,
  auto-save); hidden by default so smoke screenshots and
  the city stay uncovered, taps dismiss it instead of
  panning/placing underneath (dispatch guard). Shell
  only; compile verdict pending CI.
- Slice 8aw shell state persistence (local 2027-01-02):
  speed choice and income/property tax steps now survive
  recreate (rotation/instance-count tap) via saved
  instance state, restored labels match the native speed
  instead of resetting to 1x; saved speed wins over the
  launch intent, values clamped fail-closed. Shell only.
- Slice 8ax attract pitch (local 2027-01-02): pitch
  0.80 -> 0.74 rad, one variable after the 1100 m seed
  screenshot (CI 53320647711) filled the frame but still
  read flat carpet; host framing x -0.90..0.99 width
  1.89 stays in frame, above the 0.62 clean-shot floor.
  Presentation only; screenshot verdict pending CI.
- Slice 8ay screenshot verdict (CI 53320647711,
  2027-01-02): 8as-8au compile/run on emulator (shell
  pop=618, save ok, renderer ready, trees=27,
  projected=299; haptic compile verified, feel
  device-only); seed shot at 1100 m town fills frame,
  HUD readable, still flat carpet -- pitch step 8ax is
  the next lever, already written locally.
- Slice 8az first-launch help (local 2027-01-02): the
  bilingual help overlay opens once on first launch
  (SharedPreferences help_seen, marked immediately so
  later launches/smoke seed shots stay clean; ? reopens
  it). Smoke greps the first-launch log line. Shell only;
  compile verdict pending CI.
- Slice 8ba building drop shadows (local 2027-01-02):
  flat dark slabs (seed 16) offset -x/-z away from the
  renderer sun, length 0.12*height capped 2 m, under
  standing placement/projection buildings (roads, trees,
  ghosts, backdrop skipped), capped 640, logged as
  shadows=N and smoke-grepped. Host test_scene locks
  filter/offset/cap. Presentation only; screenshot
  verdict pending CI -- depth cue instead of another
  palette tweak after repeated flat-carpet verdicts.
- Slice 8bb in-game date (local 2027-01-02): HUD stats
  line gains Year/Month (Năm/Tháng) from the live tick
  (3600 ticks/month, 1-based, hostile clamps), pure
  city_date_line in hud.hpp with exact host tests; raw
  tick stays on the frame line for evidence.
- Slice 8bc screenshot verdict (CI 53322429331,
  2027-01-02): 8av-8ax compile/run on emulator (shell
  pop=618, save ok, renderer ready, trees=27,
  projected=299); seed shot at pitch 0.74 shows slightly
  more facade than 0.80, HUD/help button readable, city
  still flat carpet -- drop shadows 8ba are the next
  lever, already written locally.
- Slice 8bd skyline variance (local 2027-01-02): founding
  projection tier keeps 2-5 floor base, ~4% hash-slice
  houses rise to 7-9 floor landmarks (host distribution
  751/20000), so the projected town gains a skyline step
  instead of one uniform roof plane. Presentation only.
- Slice 8be rooftop details (local 2027-01-02): small
  plant-room box (seed 17) on ~60% of standing buildings
  >= 4 floors, hash-placed inside the roof, capped 320,
  logged rooftops=N and smoke-grepped; shader palette +
  window/AO/roof exclusions extended to seed 17. Host
  test_scene locks filter/roof-seat/cap. Screenshot
  verdict pending CI.
- Slice 8bg screenshot verdict (CI 53324289944,
  2027-01-02): 8az-8bb compile/run on emulator (shell
  pop=618, save ok, renderer ready, trees=27,
  projected=299, shadows=299; first-launch help log +
  date HUD "Year 1 Month 9" in seed shot); drop shadows
  are subtle at attract distance, city still flat
  carpet -- skyline landmarks 8bd + rooftop details 8be
  are the next lever, already written locally.
- Slice 8bf help guidance (local 2027-01-02): help
  overlay gains objective-line + treasury/tax guidance
  bullet (VI/EN). Shell text only.
- Slice 8bh street lamps (local 2027-01-02): slim lamp
  posts (seed 18) on every eighth road cell offset from
  the tree pattern, capped by the shared placement
  budget, logged lamps=N and smoke-grepped; shader
  exclusions extended to seed 18. Host test locks
  count/cap. Presentation only.
- Slice 8bi facade contrast (local 2027-01-02): fragment
  lighting 0.25+0.75*ndl -> 0.16+0.95*ndl, one variable
  after repeated flat-carpet verdicts; screenshot verdict
  pending CI.
- Slice 8bj parked cars (local 2027-01-02): low car boxes
  (seeds 19-22, four muted colours) on every sixth road
  cell, hash orientation, capped by the shared placement
  budget, logged cars=N and smoke-grepped; shader
  exclusions extended to seed 22. Host test_scene locks
  count/seeds/cap. Presentation only.
- Slice 8bk budget trend (local 2027-01-02): HUD stats
  line shows last monthly net beside treasury
  (+33.7k/mo, VI /tháng) via pure budget_trend_line with
  exact host tests; shell publishes last_budget().net.
- Fix (2027-01-02): placement-scene LOGI second format
  line lost its opening quote in the 8bh pile; CI run
  53326101873 host green, emulator build red on that
  line. Quote restored in the same-scope fix push.
- Slice 8bl help trend guidance (local 2027-01-02): help
  bullet explains the (+x/mo) treasury trend (VI/EN).
- Slice 8bm screenshot verdict (CI 53326685082,
  2027-01-02): 8bd-8bk compile/run on emulator (seed
  placement trees=27 projected=299 shadows=299
  rooftops=103 lamps=14 cars=18, save ok, renderer
  ready; budget trend +36.73k/mo on HUD); seed shot
  still flat carpet and now too dark -- roofs near
  black after the 8bi ambient cut. Ambient lift is
  the next lever, not another palette/outline step.
- Slice 8bn ambient lift (local 2027-01-02): fragment
  ambient 0.16 -> 0.36, directional 0.95 kept, one
  variable from the 8bm verdict. Presentation only;
  screenshot verdict pending CI.
- Slice 8bo treasury runway (local 2027-01-02): HUD
  stats append runway=~Nmo (VI dự trữ ~N tháng) only
  when last month bled, pure budget_runway_line with
  exact host tests (floor/cap/empty cases).
- Slice 8bp help runway guidance (local 2027-01-02):
  help bullet explains the runway figure (VI/EN).
- Slice 8bq housing occupancy (local 2027-01-02): HUD
  frame line appends occ=NN% (VI nhà-ở=) from live
  pop/homes, pure housing_fill_line with exact tests.
- Slice 8br jobs fill (local 2027-01-02): HUD frame
  line appends jobs=NN% (VI việc-làm=) from live
  employed/jobs, pure jobs_fill_line with exact tests.
- Slice 8bs help capacity guidance (local 2027-01-02):
  help bullet explains occ/jobs near 100% (VI/EN).
- Slice 8bt pitch step (local 2027-01-03): CI
  53328236952 seed shot bright enough after 8bn
  ambient lift, roofs still dominate at pitch 0.74;
  attract pitch 0.74 -> 0.70 rad, one variable.
- Slice 8bu player HUD (local 2027-01-03): debug
  frame/tick/tools line removed from the stats HUD
  (frame stats stay in logcat), occ/jobs fill joins
  line 1; overlay covers less city.
- Slice 8bv status line kept (local 2027-01-03):
  renderer status still shows on the HUD whenever it
  is not the healthy ready line, so failures stay
  visible without the debug line.
- Slice 8bw thermal warning (local 2027-01-03): HUD
  shows thermal only as a severe warning (VI/EN);
  raw status stays in logcat.
- Slice 8bx HUD backdrop (local 2027-01-03): stats
  background alpha 0x66 -> 0x52.
