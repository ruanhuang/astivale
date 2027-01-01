# ADR 0018: Player command bridge (design)

Status: slices 1-2 core + slice 4 clock core pushed
2027-01-02 (commit 0c8a9f1, CI run 53183780667). Shell
wiring (slices 2+4) written locally after that push:
live sim loop in android_main (GameClock ticks/frame,
drain staged tools before ticks, save once per game
month pruned to 3 generations), JNI nativePlayerTool /
nativeSetSpeed / nativeSetThermalSevere, Kotlin intent
extras (tool/district/amount/speed) + thermal listener
forwarding, emulator smoke scripted tool + live-tick
asserts. Also fixed city load reading generation 1
instead of the latest generation. Pending CI/emulator
verification on next push. Slice 3 core also written
locally: tool_palette.hpp (18 entries VI/EN labels,
amount steps, district bounds, apply counters; host +
ASan tests pass); Kotlin palette rendering written locally 2027-01-02
(bottom bar: prev/next tool, district cycle, amount step,
Apply with OK/REJECTED feedback, speed pause/1x/2x/4x;
entries mirror tool_palette.hpp ids/defaults, verified by
script; VI/EN by locale) plus treasury in the live HUD
overlay. VERIFIED 2027-01-02 commit 3db3790, CI run
53187437457 all success; emulator screenshot shows
palette bar (HOMES X100 @D0, D0, X100, APPLY, 1X) +
income/property tax row + treasury HUD; scripted tool
accepted/applied, save ok, renderer ready (SwiftShader).
The sim has 26 command types but no player-facing path to
them: the shell only shows stats. A playable vertical
slice needs touch tools -> commands without UI code ever
constructing a malformed Command.

Design (slices, each with acceptance tests):

- Slice 1 (pure core, done locally): PlayerTool enum
  (build homes/jobs/7 services/power/water/transit,
  demolish homes/jobs, zone 3 uses, income/property tax,
  maintain services) -> optional<Command>. Validation
  fails closed, never clamps: negative district, zero or
  >100000-unit build [GT], out-of-range tax, unknown tool
  value all yield no command. Demolition takes a positive
  amount, sign applied in the mapping. Maintenance budget
  splits exactly across 7 services (remainder earliest).
- Slice 2 (shell wiring, written locally): JNI
  nativePlayerTool(tool, district, amount) stages on the
  bounded queue, drained at the live sim's next tick,
  returns accepted/rejected for UI feedback; emulator
  smoke drives one scripted tool call via intent extra
  on relaunch and asserts accepted + applied + live tick
  log lines. No Compose yet: overlay tap zones slice 3.
- Slice 3 (touch UI): tool palette + district tap target
  on the overlay, treasury/population HUD from
  DistrictSummary; Vietnamese + English labels.
- Slice 4 (game loop): pause/speed controls mapping to
  ticks per frame with the thermal slow-down rule from
  the master plan (game time slows visibly, never heats).
  Core: GameClock integer accumulator, pause/1x/2x/4x,
  thermal-severe halves speed, stall cap 240 ticks/frame
  with dropped_ticks accounting. Shell wiring written
  locally: frame time -> ticks while window ready,
  startup month + generation save unchanged as smoke
  evidence (15 s launch ~900 ticks, no extra generation),
  then one save per game month (3600 ticks) pruned to 3.

Not in scope: undo (command log replay covers audit),
multiplayer, mod tools. Final-only unchanged.
