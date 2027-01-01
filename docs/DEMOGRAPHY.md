# Demography

Monthly cohort step (plan 11): births only from fertile age
bands (2 prime, 3 lower, 4 residual) into the (district,
band 0, parent income) cell; mortality concentrated in band 5.
Base rates 11/8 per mille [GT], exact accounting
`total_after == total_before + births - deaths` including
housing-cap refusals.

Needs-driven modulation (per district, from effective staffed
coverage, ADR 0006): health coverage lowers the death
multiplier (1300 at none, 1000 at neutral 500, 700 at full);
education coverage lowers the birth multiplier (demographic
transition, 1150/1000/850) and health nudges births +/-50.
Multipliers clamp to [500, 1600]: services modulate demography,
never switch it off. Host A/B (600k residents, 12 months):
deaths 71,995 bare-health vs 41,534 full-health; births 24,564
no-education vs 18,157 full-education. All numbers [GT]
placeholders until balance passes; staffing reads employed as
of month entry, so a jobs-poor district also gets weaker
health/education effects until employment recovers.

Pollution (ADR 0011 slice 3, derived from jobs/green, nothing
saved): death multiplier += pollution/5 [GT] (industrial
750 -> +150), same [500, 1600] clamp; health coverage offsets
but at equal coverage the polluted district still dies more.
Host A/B (600k, 12 months, neutral health/education): deaths
57,302 clean vs 64,778 at pollution 750. Environment need
also reads pollution (slice 2): effective green env minus
pollution/2, exposed in DistrictSummary and the shell log.
