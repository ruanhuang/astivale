#pragma once
// ADR 0015 slice 1: pure congestion core. Commute load vs
// transport capacity -> congestion, BPR-style travel-time
// factor, and a bounded utility penalty. Integer/fixed-point
// only, deterministic, no state: wiring into Sim (commuter
// matrix per district pair) is slice 2. All constants [GT]
// placeholders until benchmarked against a playable city.
#include <cstdint>

namespace astivale::sim {

// Congestion in milli (1000 = load equals capacity), capped
// at 2000 so downstream penalties stay bounded. No capacity
// with load is worst-case 2000; no load is 0. Hostile
// negatives clamp to 0.
inline int64_t congestion_milli(int64_t load, int64_t capacity) {
  if (load <= 0) return 0;
  if (capacity <= 0) return 2000;
  __int128 v = static_cast<__int128>(load) * 1000 / capacity;
  return v > 2000 ? 2000 : static_cast<int64_t>(v);
}

// Travel-time factor in milli (1000 = free flow). Quadratic
// BPR shape: at capacity (1000) trips take 2x, at the 2000
// cap 5x. Input clamped to [0, 2000].
inline int64_t travel_time_factor_milli(int64_t congestion) {
  const int64_t c =
      congestion < 0 ? 0 : congestion > 2000 ? 2000 : congestion;
  return 1000 + c * c / 1000;
}

// Utility penalty in milli points, bounded [0, 300]:
// congestion contributes up to 200 (c/10), commute distance
// in grid cells up to 100 (20 per cell). Local, free-flow
// commutes pay 0 so founding towns are unaffected.
inline int64_t commute_utility_penalty_milli(int64_t congestion,
                                             int64_t distance_cells) {
  const int64_t c =
      congestion < 0 ? 0 : congestion > 2000 ? 2000 : congestion;
  const int64_t d = distance_cells < 0 ? 0 : distance_cells;
  const int64_t dist_part = d * 20 > 100 ? 100 : d * 20;
  const int64_t total = c / 10 + dist_part;
  return total > 300 ? 300 : total;
}

}  // namespace astivale::sim
