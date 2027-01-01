#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "astivale/core/fixed.hpp"

namespace astivale::sim {

// Land-use zoning pure core (ADR 0009 slice 1; no Sim state
// yet). The player zones a per-district ceiling by use;
// development each month closes a deterministic share of
// the unbuilt zoned gap, scaled by district utility
// (demand), so growth has a readable cause. Slice 2 wires
// ceilings into Sim/snapshot and enqueues construction
// rows (ADR 0008) for the developed units instead of
// instant capacity; that is why already-queued units are
// an input here: gap = ceiling - built - queued.
// Built above the ceiling never shrinks here; gradual
// dezone abandonment is zoning_abandon_month below.
// Hostile input fails
// closed: applied=false and outputs echo the inputs.
// All rates are hypotheses [GT] until playtest/benchmark.
inline constexpr int kZoneUses = 3;
enum ZoneUse : int {
  kZoneResidential = 0,  // homes
  kZoneCommercial = 1,   // jobs
  kZoneCivic = 2,        // services
};
inline constexpr int64_t kMaxZonedUnits =
    int64_t{4'000'000'000LL};
// Share of the gap developed per month at full demand
// (utility 1000 milli): 80 permille [GT]. At utility <= 0
// there is no demand and nothing develops.
inline constexpr int64_t kZoneDevelopPermille = 80;
// ADR 0022 slice 2: zoning development claims at most
// this many real placement cells per district per month
// [GT]; one claimed cell carries one developed unit, the
// rest stays district-wide so a huge ceiling cannot
// reserve the whole district and starve manual placement.
inline constexpr int64_t kZoningCellClaimsPerMonth = 8;

struct ZoningMonth {
  bool applied = false;
  std::array<int64_t, kZoneUses> developed{};
  std::array<int64_t, kZoneUses> gap_after{};
};

inline bool zoning_inputs_valid(
    const std::array<int64_t, kZoneUses>& ceilings,
    const std::array<int64_t, kZoneUses>& built,
    const std::array<int64_t, kZoneUses>& queued,
    int64_t utility_milli) {
  if (utility_milli < -1000 || utility_milli > 1000)
    return false;
  for (int u = 0; u < kZoneUses; ++u) {
    if (ceilings[u] < 0 || ceilings[u] > kMaxZonedUnits ||
        built[u] < 0 || built[u] > kMaxZonedUnits ||
        queued[u] < 0 || queued[u] > kMaxZonedUnits)
      return false;
  }
  return true;
}

// One month of development. Exact integer accounting:
// developed[u] <= gap before, gap_after = gap before -
// developed (floored at 0 when built+queued already meets
// or exceeds the ceiling). A positive gap with positive
// demand always develops at least 1 unit, so small zones
// cannot stall forever on rounding.
inline ZoningMonth zoning_develop_month(
    const std::array<int64_t, kZoneUses>& ceilings,
    const std::array<int64_t, kZoneUses>& built,
    const std::array<int64_t, kZoneUses>& queued,
    int64_t utility_milli) {
  ZoningMonth out;
  for (int u = 0; u < kZoneUses; ++u) {
    int64_t gap = ceilings[u] - built[u] - queued[u];
    out.gap_after[u] = gap > 0 ? gap : 0;
  }
  if (!zoning_inputs_valid(ceilings, built, queued,
                           utility_milli))
    return out;
  out.applied = true;
  if (utility_milli <= 0) return out;
  for (int u = 0; u < kZoneUses; ++u) {
    int64_t gap = out.gap_after[u];
    if (gap <= 0) continue;
    // gap <= 4e9, product <= 4e9*80*1000 = 3.2e14: int64-safe.
    int64_t dev = gap * kZoneDevelopPermille *
                  utility_milli / 1'000'000;
    if (dev < 1) dev = 1;
    if (dev > gap) dev = gap;
    out.developed[u] = dev;
    out.gap_after[u] = gap - dev;
  }
  return out;
}

// Dezone abandonment pure core (ADR 0009 slice 3): when a
// ceiling sits below built capacity, the excess is removed
// gradually -- 50 permille of the excess per month [GT],
// at least 1 unit while any excess remains -- never an
// instant eviction and never below the ceiling. The caller
// only applies this to districts with a zoning row (an
// unzoned district's direct builds are not abandonment
// candidates) and pays salvage per removed unit. Exact
// accounting: abandoned[u] <= excess[u], excess_after =
// excess - abandoned. Hostile input fails closed.
inline constexpr int64_t kZoneAbandonPermille = 50;
struct ZoningAbandonMonth {
  bool applied = false;
  std::array<int64_t, kZoneUses> abandoned{};
  std::array<int64_t, kZoneUses> excess_after{};
};
inline ZoningAbandonMonth zoning_abandon_month(
    const std::array<int64_t, kZoneUses>& ceilings,
    const std::array<int64_t, kZoneUses>& built) {
  ZoningAbandonMonth out;
  for (int u = 0; u < kZoneUses; ++u) {
    const int64_t excess = built[u] - ceilings[u];
    out.excess_after[u] = excess > 0 ? excess : 0;
  }
  if (!zoning_inputs_valid(ceilings, built, {0, 0, 0}, 0))
    return out;
  out.applied = true;
  for (int u = 0; u < kZoneUses; ++u) {
    const int64_t excess = out.excess_after[u];
    if (excess <= 0) continue;
    // excess <= 4e9, product <= 2e11: int64-safe.
    int64_t gone = excess * kZoneAbandonPermille / 1000;
    if (gone < 1) gone = 1;
    if (gone > excess) gone = excess;
    out.abandoned[u] = gone;
    out.excess_after[u] = excess - gone;
  }
  return out;
}

// Zoning cost quote (ADR 0009 slice 2 preparatory, pure):
// zoning one unit of ceiling costs treasury money, cheaper
// than building it directly (budget.hpp construction
// costs homes 4 / jobs 6 / services 2..12): residential 1,
// commercial 1, civic 2 [GT]. Like construction_quote, an
// unaffordable request zones only the affordable whole
// units (exact spend, never into deficit) and reports
// zoned vs requested so the shortfall is visible.
struct ZoneQuote {
  int64_t unit_cost = 0;
  int64_t zoned = 0;  // whole units actually zoned
  int64_t spent = 0;  // zoned * unit_cost, exact
  bool fully_funded = false;
};
inline int64_t zone_unit_cost(int use) {
  static constexpr int64_t kZoneCost[kZoneUses] = {1, 1, 2};
  return use < 0 || use >= kZoneUses ? 0 : kZoneCost[use];
}
inline ZoneQuote zone_quote(int use, int64_t requested,
                            int64_t treasury) {
  ZoneQuote q;
  if (use < 0 || use >= kZoneUses || requested <= 0 ||
      requested > kMaxZonedUnits)
    return q;
  q.unit_cost = zone_unit_cost(use);
  const int64_t funds = treasury > 0 ? treasury : 0;
  const int64_t affordable = funds / q.unit_cost;
  q.zoned = requested < affordable ? requested : affordable;
  q.spent = q.zoned * q.unit_cost;
  q.fully_funded = q.zoned == requested;
  return q;
}

// Zoned ceilings as Sim state (ADR 0009 slice 2): one row
// per zoned district, insertion order, unique district ids.
// A district with no row has ceiling 0 for every use (direct
// builds still work; zoning only adds development). Hostile
// rows fail invariants; restore drops a broken table whole.
struct ZoningRow {
  int32_t district = 0;
  std::array<int64_t, kZoneUses> ceilings{};
};
struct ZoningTable {
  std::vector<ZoningRow> rows;
  bool invariants_hold() const {
    for (size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].district < 0) return false;
      for (int u = 0; u < kZoneUses; ++u)
        if (rows[i].ceilings[u] < 0 ||
            rows[i].ceilings[u] > kMaxZonedUnits)
          return false;
      for (size_t j = i + 1; j < rows.size(); ++j)
        if (rows[j].district == rows[i].district) return false;
    }
    return true;
  }
  size_t find(int32_t district) const {
    for (size_t i = 0; i < rows.size(); ++i)
      if (rows[i].district == district) return i;
    return rows.size();
  }
  // Find or append (append order is command order).
  size_t ensure(int32_t district) {
    const size_t i = find(district);
    if (i < rows.size()) return i;
    rows.push_back(ZoningRow{district, {}});
    return rows.size() - 1;
  }
  std::array<int64_t, kZoneUses> ceilings_of(
      int32_t district) const {
    const size_t i = find(district);
    return i < rows.size() ? rows[i].ceilings
                           : std::array<int64_t, kZoneUses>{};
  }
  int64_t total_ceiling(int use) const {
    __int128 t = 0;
    if (use >= 0 && use < kZoneUses)
      for (const auto& r : rows) t += r.ceilings[use];
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  uint64_t state_hash() const {
    uint64_t h = core::kHashSeed;
    h = core::hash_mix(h, rows.size());
    for (const auto& r : rows) {
      h = core::hash_mix(
          h, static_cast<uint64_t>(
                 static_cast<uint32_t>(r.district)));
      for (int u = 0; u < kZoneUses; ++u)
        h = core::hash_mix(
            h, static_cast<uint64_t>(r.ceilings[u]));
    }
    return h;
  }
};

}  // namespace astivale::sim
