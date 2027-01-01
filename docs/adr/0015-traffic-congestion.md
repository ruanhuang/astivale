# ADR 0015: Traffic congestion (design)

Status: design + slice 1 implemented locally 2027-01-02
(pure congestion core in congestion.hpp, pending CI).
Commuting is distance-ordered (ADR 0013 slice 2) but free:
a commuter crossing the whole city costs the same utility
as a local hire, and transport capacity only feeds the
transport need coverage. Master plan mesoscopic traffic
needs load-vs-capacity pressure before roads exist.

Design (slices, each with acceptance tests):

- Slice 1 (pure core): congestion_milli(load, capacity)
  capped 2000, BPR-style travel_time_factor_milli
  (1000 free flow, 2000 at capacity, 5000 at cap), bounded
  commute utility penalty [0,300] from congestion +
  distance. Integer only, hostile inputs clamp.
- Slice 2 (commuter matrix): assign_employment_districts
  also reports per-district commuters in/out (exact
  conservation vs total commuters); district congestion
  from (in+out) vs transport_capacity; summary + shell
  log field. No utility effect yet.
- Slice 3 (utility wiring): resident-weighted commute
  penalty into district utility/migration; A/B twin
  (same jobs, transport capacity 0 vs ample) must show
  the congested twin growing slower; headless re-baseline
  recorded. Snapshot only if congestion becomes state
  (derived from cohorts/districts, so likely none).

Not in scope: road network, routing (P2 bench stays a
bench), vehicles, transit modes. Final-only unchanged.
