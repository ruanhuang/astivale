#pragma once
// Exact-conservation integer transfer primitives (master plan
// 11.4): stochastic rounding and largest-remainder apportionment.
// Every population/economy move is an integer transfer between
// cells, so totals conserve exactly and results are deterministic
// for a given counter-RNG key on every device/thread count.
#include <cstddef>
#include <cstdint>
#include <vector>

#include "astivale/core/fixed.hpp"

namespace astivale::core {

// floor(x) + [u < frac(x)], u from counter RNG keyed by
// (seed, district, cell, process, tick) at the call site.
// x must be >= 0; negative input clamps to 0 (fail-safe).
inline int64_t stochastic_round(Fixed x, uint64_t rng_u) {
  if (x.raw <= 0) return 0;
  int64_t whole = x.raw >> Fixed::kFracBits;
  uint32_t frac = static_cast<uint32_t>(x.raw);
  uint32_t u = static_cast<uint32_t>(rng_u >> 32);
  return whole + (u < frac ? 1 : 0);
}

// Split `total` (>=0) across weights (>=0) proportionally with
// largest-remainder rounding; ties break by lowest index.
// Sum(out) == total exactly whenever total==0 or some weight > 0;
// all-zero weights with total>0 returns false, out untouched.
inline bool largest_remainder(int64_t total,
                              const std::vector<int64_t>& weights,
                              std::vector<int64_t>* out) {
  if (total < 0 || !out) return false;
  __int128 wsum = 0;
  for (int64_t w : weights) {
    if (w < 0) return false;
    wsum += w;
  }
  if (wsum == 0) {
    if (total != 0) return false;
    out->assign(weights.size(), 0);
    return true;
  }
  std::vector<int64_t> result(weights.size(), 0);
  std::vector<__int128> remainder(weights.size(), 0);
  int64_t assigned = 0;
  for (size_t i = 0; i < weights.size(); ++i) {
    __int128 exact = static_cast<__int128>(total) * weights[i];
    result[i] = static_cast<int64_t>(exact / wsum);
    remainder[i] = exact % wsum;
    assigned += result[i];
  }
  // Hand out the leftover (< n) one by one, largest remainder
  // first, index tie-break: deterministic, no sort needed at
  // cohort-table sizes and stable across platforms.
  for (int64_t left = total - assigned; left > 0; --left) {
    size_t best = 0;
    for (size_t i = 1; i < weights.size(); ++i)
      if (remainder[i] > remainder[best]) best = i;
    result[best] += 1;
    remainder[best] = -1;  // each cell gains at most one leftover
  }
  *out = result;
  return true;
}

}  // namespace astivale::core
