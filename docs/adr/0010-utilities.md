# ADR 0010: Utilities gate development (design)

Status: slices 1-2 implemented 2027-01-01 (slice 1 pure
core factor 1000/500/100, dev A/B 648/324/64; slice 2
state: power/water columns, commands 24/25, construction
kinds 9/10 cost 8/6 build 4/3 months [GT], upkeep
1/unit/month, snapshot v13 AVDT v4, v12-and-older migrate
power=water=homes+jobs, development demand x factor;
host A/B powered queued 110 vs unpowered 10 after
1 month). Slice 3 implemented locally 2027-01-01
(housing need scaled 250+750*worse_coverage/1000 [GT],
wired into migration + DistrictSummary utility; A/B
utility 583 serviced vs 427 unserviced, 12-month pop
1572 vs 1408, headless seed42 100k pop 2789 hash
a3ec35c638b802ab as the headless city has no utilities;
CI pending next push). Picked after
zoning slices 1-3: zoning now creates growth, but nothing
can stall it except demand, so the player has no
infrastructure verb. Utilities are the classic readable
cause ("no power, no development") and fit the aggregate
district table without per-building state.

Problem: homes/jobs/services develop toward zoned ceilings
whenever utility (demand) is positive. Real city builders
gate growth on power/water coverage; without a gate, civic
capacity is only a needs input and there is no reason to
build infrastructure ahead of growth.

Design (slices, each with acceptance tests):

- Slice 1 (pure core): utility coverage per district from
  power/water capacity vs built homes+jobs (demand units
  [GT]: home 1, job 1), coverage milli capped 1000,
  development factor = min(power, water) coverage mapped
  to [0,1000] with a floor of 100 [GT] so an unpowered
  district still creeps instead of hard-stalling; hostile
  input fails closed. A/B: full coverage develops strictly
  faster than zero coverage at equal zoning/demand.
- Slice 2 (state): power/water capacity columns in
  DistrictTable (condition + staffing reuse ADR 0006),
  build commands 24/25 with construction costs [GT],
  snapshot v13 (AVDT v4 rows; v12-and-older migrate
  capacity = built homes+jobs so existing cities do not
  stall), development demand multiplied by the slice 1
  factor, shell/headless log fields.
- Slice 3 (needs): unpowered/unwatered share feeds the
  housing need s_k (plan 11.3) so migration also reads
  utilities; abandonment interplay unchanged (excess
  still sheds at 50 permille/month).

Not in scope: per-building hookups, grid topology/flow,
pollution, utility pricing. Rates are [GT] until playtest.
