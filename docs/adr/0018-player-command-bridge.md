# ADR 0018: Player command bridge (design)

Status: slices 1-2 core implemented locally 2027-01-02
(player_tools.hpp mapping + bounded thread-safe staging
queue, drain stamps next tick; pending CI). JNI/shell
wiring still to do: sim currently advances one startup
month then renders statically, so a live sim loop
(slice 4) must land before taps can affect the city.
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
- Slice 2 (shell wiring): JNI nativePlayerTool(tool,
  district, amount) enqueues at next tick on the live Sim,
  returns accepted/rejected for UI feedback; emulator
  smoke drives one scripted tool call via intent extra
  and asserts the queued/log evidence. No Compose yet:
  overlay tap zones are slice 3.
- Slice 3 (touch UI): tool palette + district tap target
  on the overlay, treasury/population HUD from
  DistrictSummary; Vietnamese + English labels.
- Slice 4 (game loop): pause/speed controls mapping to
  ticks per frame with the thermal slow-down rule from
  the master plan (game time slows visibly, never heats).
  Core done locally: GameClock integer accumulator,
  pause/1x/2x/4x, thermal-severe halves speed, stall cap
  240 ticks/frame with dropped_ticks accounting. Shell
  wiring (live sim loop in android_main, periodic save)
  remains, with slice 2 JNI.

Not in scope: undo (command log replay covers audit),
multiplayer, mod tools. Final-only unchanged.
