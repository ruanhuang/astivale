#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "astivale/core/fixed.hpp"

namespace astivale::sim {

// Authoritative population state as aggregate cohort tables (SoA),
// never per-resident objects. A cohort is one (district, age band,
// income band) cell. Integer counts only; updates iterate in fixed
// index order so results are thread-count and device independent
// when combined with core::parallel_for disjoint slices.
struct CohortTable {
  std::vector<int32_t> district;   // district id per cohort
  std::vector<int64_t> residents;  // authoritative count
  std::vector<int64_t> employed;
  std::vector<int64_t> income;     // fixed-point raw (Q32.32) per month

  size_t size() const { return residents.size(); }
  void resize(size_t n) {
    district.assign(n, 0);
    residents.assign(n, 0);
    employed.assign(n, 0);
    income.assign(n, 0);
  }
  // Invariants (master plan 11.5, I1-I3 subset for this table):
  // consistent column lengths, non-negative counts, employed is a
  // subset of residents. Checked in debug/property tests; a false
  // result means a transfer bug, never a state to save or render.
  bool invariants_hold() const {
    if (district.size() != residents.size() ||
        employed.size() != residents.size() ||
        income.size() != residents.size())
      return false;
    for (size_t i = 0; i < size(); ++i) {
      if (district[i] < 0 || residents[i] < 0 || employed[i] < 0 ||
          income[i] < 0)
        return false;
      if (employed[i] > residents[i]) return false;
    }
    return true;
  }
  int64_t total_residents() const {
    int64_t t = 0;
    for (int64_t v : residents) t += v;
    return t;
  }
  uint64_t state_hash() const {
    uint64_t h = core::kHashSeed;
    for (size_t i = 0; i < size(); ++i) {
      h = core::hash_mix(h, static_cast<uint64_t>(district[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(residents[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(employed[i]));
      h = core::hash_mix(h, static_cast<uint64_t>(income[i]));
    }
    return h;
  }
};

}  // namespace astivale::sim
