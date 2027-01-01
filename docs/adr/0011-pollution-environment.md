# ADR 0011: Pollution and environment need (design)

Status: slice 1 pure core implemented locally
2027-01-01 (dimensionless industrial share jobs/(homes+
jobs), green coverage halves pollution at full cover,
environment = green coverage - pollution/2 [GT];
founding city pollution 115 env 943, industrial twin
750/0, half vs full green env 313 vs 875; CI pending
next push). Slices 2-3 not started. Picked
after ADR 0010 utilities: jobs currently have no downside
and green capacity is a plain coverage input, so there is
no readable trade-off between industry and liveability.
Plan 11.3 lists environment as a need s_k and plan 11.4
makes death rates depend on pollution and health
coverage; neither reads pollution yet.

Problem: a district can stack unlimited jobs beside homes
and only gain (employment, income, tax). Green capacity
raises the environment need like any other service, with
no link to what it is offsetting.

Design (slices, each with acceptance tests):

- Slice 1 (pure core): district pollution milliunits from
  built jobs (emission per job [GT]) minus green capacity
  absorption (per green unit [GT]), clamped [0, 1000];
  environment need s_k = green coverage scaled down by
  pollution share, exact integer arithmetic, hostile
  input fails closed. A/B: equal green, more jobs reads
  strictly worse environment; equal jobs, more green
  reads strictly better; zero jobs means zero pollution.
- Slice 2 (state/wiring): no new saved columns if
  pollution derives from jobs + green already in
  DistrictTable (preferred: derived, snapshot unchanged);
  environment need in needs_from_services_staffed reads
  pollution; DistrictSummary exposes pollution milli so
  HUD and sim agree; shell districts log appends it.
  Migration A/B: industrial twin grows slower than clean
  twin at equal homes/jobs/services.
- Slice 3 (health): death-rate multiplier reads pollution
  alongside health coverage (plan 11.4), clamped to the
  existing demographic multiplier band; A/B deaths
  strictly higher in the polluted twin at equal health
  coverage; exact accounting unchanged.

Not in scope: wind/dispersion between districts, per-
industry emission classes, noise, land-value pricing.
Rates are [GT] until playtest. Abandonment and zoning
interplay unchanged.
