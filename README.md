# Astivale: City Builder

Android city-building game with a custom narrow native engine:
C++20 simulation core, Vulkan renderer, Kotlin shell.
Aggregate tables are authoritative; visible people and vehicles are
deterministic projections. Simulation is deterministic (integer and
fixed-point, command log per tick) and platform-independent.

Status: Phase 0 prototypes mostly written; Phase 1 foundations
started (log ring, headless runner, command-log/snapshot/save
codecs with corruption tests (snapshot v20: cohorts with age/income bands + per-district
homes/jobs/service capacity inside Sim, population and citywide
totals derived, v1-v7 saves migrate; district commands,
command log v2), save store on pinned SQLite 3.55.0
fetched+hash-verified in CI, radix-heap traffic bench with
identical flow checksum, per-district utility (needs s_k,
resident-weighted per-income-band weights ADR 0005 slice 2b)
external migration + wage income in the monthly step,
docs/MIGRATION.md; district geography (spiral cells,
snapshot v20, ADR 0013 slices 1-3 distance-ordered
commuting + centrality land value), shell city
persistence (city.db load-or-found + generation write +
bounded generations, ADR 0014 slices 1-3), traffic
congestion (commuter matrix, per-district congestion vs
transport capacity, commute penalty in utility/migration,
ADR 0015 slices 1-3), transit capacity state (mode split, crowding,
command 26, snapshot v20, road congestion after split +
crowding penalty in utility/migration + fare revenue,
ADR 0016 slices 1-4), goods supply (per-district stock,
production at workplace district, consumption at home,
snapshot v20, shortage drags food need/utility, surplus trade
nearest-first, ADR 0017 slices 1-4), player tool -> command
bridge with fail-closed validation + bounded staging queue
+ game clock + live sim loop with monthly saves (ADR 0018
slices 1-2/4, emulator-verified: scripted tool accepted,
applied at tick 7201, live ticks advance; Kotlin touch
palette + treasury HUD emulator-verified commit 3db3790),
touch camera core + shared view-projection + tap-picking
math (ADR 0019 slices 1-2 CI-verified commit c09dc72;
slice 3 gesture/tap wiring + slice 4 inertia/double-tap
+ district info + ADR 0020 objectives HUD CI/emulator-
verified commit 066aeac run 53191031768, objective line
in screenshot; slice 3 completion tracker/toast + cam-intent
defer + unit-box winding lock CI/emulator-verified commit
9ed510a run 53192813180, district info len=101 in logcat;
ADR 0021 cell placement + ADR 0022 zoning auto-builder +
ADR 0023 road cells + ADR 0024 new-city reset, all
CI/emulator-verified 2027-01-02; founding-district
presentation ADR 0025 option B: playable clearing,
backdrop taper/thinning, warm founding plot, aggregate
house projection wired into shell scene, dynamic
clearing by live district ids, backdrop desaturation
flag so the playable town dominates; expansion districts
ADR 0026 slices 1-6d CI/emulator-verified (eligibility/
cost core, kFoundDistrict command, palette tool + HUD
gate line, headless balance probe, emulator founding +
D2 build proof with immediate tool-save persistence,
empty-district seed hint queued-aware, seeded D2 gains
480 residents in six months host-verified, seed-bundle
tool with queued-aware hint (slice 6r: all seven
services, 169000 at x5 costs), growth-guidance HUD hint;
attract camera centred on the founding pair; slices
6e-6l treasury/balance/shell-start/objectives probes
CI-verified: money is non-binding from the founding
buffer onward, construction costs x5 are the tune
knob, upkeep raises would sink the founding town,
idle start reaches the D2 gate at month 4 but
asymptotes below D3 so expansion stays build-driven;
objective 1 lands at the month-4 D2 gate, objective 2
needs services + more building as utility dilutes),
slices 7k-8p objective-4/5/6/7 sizing + levy cap/twins + player-building prominence + HUD compact counts (k/M/B, founding exact) host-verified:
per-need pacing (homes/jobs pop/16, services pop/6)
clears 50000 pop at utility 924, 100000 at 930,
500000 at cycle 21 and 1000000 at cycle 24 (utility
914) in 3 districts, where uniform rounds decay under
600; pace-growth/maintain/staff HUD hints surface the
lessons; admin-overhead sink (36/resident/month above
50k) bounds late treasury surplus; park-heavy green
(>5x residents) lifts the environment ceiling
per-district
summaries with unemployment, service quality tiers and age
structure/dependency ratio; cohort age/income bands with
participation, immigrant distribution, aging and age-band
demography (births into band 0, mortality concentrated in
band 5, health/education coverage modulates birth/death
rates per district, docs/DEMOGRAPHY.md; ADR 0005 slices 1-5,
snapshot v20 with treasury + income/property-tax policy,
construction costs with founding treasury, ADR 0007;
service condition + maintenance, ADR 0006;
construction queue wired into Sim with milli-progress
pacing, snapshot v20 AVCQ persistence and cancel command,
ADR 0008 slices 1-3; land-use zoning commands/ceilings/development,
ADR 0009 slices 1-2, docs/ZONING.md); instanced-city
scene with avenue gaps, skewed floor-quantised heights,
height tint and aerial fog; HUD compact counts +
projection facade variety 8r-8t + plot border/checker 8u-8v + street trees/window bands/
district checker 8y-8aa, camera pitch/base AO 8ac-8ad, launcher icon + VI/EN HUD 8ag-8ai CI/emulator-verified commit 2dbfd41 run 53315365621; backdrop dimming/player roof outline/feedback VI/startup-error VI/TalkBack labels 8aj-8an CI/emulator-verified commit 92fa869 run 53317159583; meaningful TalkBack descriptions/48dp touch targets/stats-HUD label 8ao-8ar CI/emulator-verified commit d1292d8 run 53318886372; attract distance 1100 m + haptic feedback 8as-8at, in-game bilingual help + shell state persistence + pitch 0.74 8av-8ax, first-launch help + building drop shadows + in-game date 8az-8bb, skyline landmark variance/rooftop details/street lamps/facade contrast/parked cars/budget trend 8bd-8bk CI/emulator-verified commit da85b79 run 53326685082; help trend guidance + ambient lift + treasury runway 8bl-8bp CI/emulator-verified commit b17d2b4 run 53328236952; housing/jobs fill HUD 8bq-8bs CI/emulator-verified commit 47b1909 run 53329807385; pitch 0.70 + player HUD/thermal/backdrop 8bt-8bx local). First on-device run (v0.0.1, Galaxy
A32 SM-A325F/DS, Android 13) crashed on launch; v0.0.2 hardens
the Vulkan/shell failure paths and shows any remaining error on
screen instead of dying. Delivery is final-only: no intermediate
builds go to the owner; development self-verifies via CI host
tests (ASan/UBSan + TSan), a debug APK (GameActivity shell,
arm64-v8a, 16 KB alignment checked, Vulkan instanced-city
prototype), and an x86_64 emulator smoke gate
(docs/EMULATOR_GATE.md). Nothing here is a playable game yet;
real-device performance is unverified until final.

Layout follows the master plan: `native/core`, `native/sim`,
`native/save`, `native/presentation`, `native/render`,
`native/platform`, `native/bridge`, `app`, `shaders`, `data`,
`tools`, `tests`, `bench`, `third_party`, `docs`.