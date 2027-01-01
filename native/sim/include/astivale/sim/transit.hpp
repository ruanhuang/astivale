#pragma once
// ADR 0016 slice 1: pure transit mode-split core. Commuters
// split between road (existing transport_capacity) and a
// future transit_capacity: a bounded share is willing to
// ride transit, transit carries at most its capacity, the
// rest drive. Integer only, deterministic, no state; the
// transit_capacity column + snapshot are slice 2, utility
// wiring slice 3. All constants [GT] placeholders.
#include <cstdint>
#include "astivale/sim/congestion.hpp"

namespace astivale::sim {

// Share of commuters willing to ride transit when capacity
// exists, per mille [GT]. Caps mode shift so roads never
// empty completely just because transit is built.
inline constexpr int64_t kTransitWillingPerMille = 600;

struct ModeSplit {
  int64_t road_riders = 0;
  int64_t transit_riders = 0;
};

// Split commuters between road and transit. Exact
// conservation: road + transit == max(commuters, 0).
// No transit capacity (the pre-ADR-0016 world) puts every
// commuter on the road, so existing behaviour is unchanged
// until transit is built. Hostile negatives clamp to 0;
// overflow-safe via __int128.
inline ModeSplit split_commuters(int64_t commuters,
                                 int64_t transit_capacity) {
  ModeSplit out;
  if (commuters <= 0) return out;
  const int64_t cap = transit_capacity < 0 ? 0 : transit_capacity;
  const __int128 willing = static_cast<__int128>(commuters) *
                           kTransitWillingPerMille / 1000;
  out.transit_riders =
      willing > cap ? cap : static_cast<int64_t>(willing);
  out.road_riders = commuters - out.transit_riders;
  return out;
}

// Road congestion after the split: only road riders load
// the road capacity. With no transit this equals
// congestion_milli(commuters, road_capacity) exactly.
inline int64_t road_congestion_milli(int64_t commuters,
                                     int64_t road_capacity,
                                     int64_t transit_capacity) {
  return congestion_milli(
      split_commuters(commuters, transit_capacity).road_riders,
      road_capacity);
}

// Transit crowding in milli (1000 = riders equal capacity),
// same cap as road congestion. Nobody riding is 0 even
// with no capacity built.
inline int64_t transit_crowding_milli(int64_t commuters,
                                      int64_t transit_capacity) {
  const int64_t riders =
      split_commuters(commuters, transit_capacity).transit_riders;
  return congestion_milli(riders, transit_capacity);
}

// Utility penalty for transit crowding, bounded [0, 50]
// milli points: a full-but-not-overflowing service costs
// 25, the 2000 cap costs 50. Deliberately smaller than the
// road commute penalty (ADR 0015) so shifting modes stays
// attractive. Input clamped to [0, 2000].
inline int64_t transit_crowding_penalty_milli(int64_t crowding) {
  const int64_t c =
      crowding < 0 ? 0 : crowding > 2000 ? 2000 : crowding;
  return c / 40;
}

}  // namespace astivale::sim
