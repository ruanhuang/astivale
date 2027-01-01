# City budget (ADR 0007)

Monthly step, after wage income assignment:

- Income tax: `income_tax_per_mille` (default 100 = 10% [GT],
  player policy via command type 11, clamped [0, 1000]) on
  floored wage income.
- Upkeep per capacity unit per month [GT]: health 3,
  education 2, transport 2, food/leisure/safety/green 1,
  plus 1 per home and per job.
- Treasury balance saturates at +/-4e12; negative is a
  deficit, reported openly, never hidden. Upkeep is due
  even with no residents (it is charged on what is built).
- State: treasury + tax policy live in Sim, are covered by
  the state hash, and persist in snapshot v8 (v7 and older
  migrate treasury 0, tax 100). The shell log line carries
  `treasury= tax_pm= budget_net=`; headless prints
  `treasury= tax_pm=`.
- Not yet: tax burden in utility (disposable income),
  property/business/consumption taxes, loans/interest,
  construction costs, maintenance spending (ADR 0006
  slice 2, pure condition core in `sim/condition.hpp`).

Host evidence (placeholder rates, not balance tuning):
taxed city (100 per mille) treasury 131100 after 3 months
vs untaxed -3900 at identical population; headless seed 42
/ 100k ticks treasury 4973250, pop 2929.
