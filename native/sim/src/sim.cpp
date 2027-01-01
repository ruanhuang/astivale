#include "astivale/sim/sim.hpp"
#include <algorithm>

namespace astivale::sim {
namespace {
// Saturating add clamped to [0, kMaxCount]: corrupt/hostile command
// amounts can never drive counts negative or overflow int64, and
// the result stays deterministic on every device.
constexpr int64_t kMaxCount = int64_t{4'000'000'000'000LL};
int64_t clamped_add(int64_t cur, int64_t delta) {
  __int128 v = static_cast<__int128>(cur) + delta;
  if (v < 0) return 0;
  if (v > kMaxCount) return kMaxCount;
  return static_cast<int64_t>(v);
}
// Placeholder demographic rates until services/housing drive them
// (docs/SNAPSHOT_V2.md decision 2).
constexpr int64_t kBirthPerMille = 11;
constexpr int64_t kDeathPerMille = 8;
}  // namespace

void Sim::tick() {
  ++tick_;
  std::vector<Command> rest;
  for (const Command& c : pending_) {
    if (c.tick > tick_) { rest.push_back(c); continue; }
    switch (c.type) {
      case CommandType::kAddResidents: {
        // Until district assignment commands exist, residents join
        // the founding cohort (district 0).
        if (cohorts_.size() == 0) cohorts_.resize(1);
        int64_t after = clamped_add(cohorts_.residents[0], c.amount);
        cohorts_.residents[0] = after;
        if (cohorts_.employed[0] > after) cohorts_.employed[0] = after;
        break;
      }
      case CommandType::kBuildHomes:
        homes_ = clamped_add(homes_, c.amount); break;
    }
  }
  pending_.swap(rest);
  // Monthly demographic step over cohorts, housing-capped. Integer
  // only; seed/tick-keyed stochastic rounding (cohorts.hpp).
  if (tick_ % 3600 == 0 && population() > 0) {
    const int64_t capacity = homes_ > 0 ? homes_ * 3 : -1;
    cohort_monthly_step(&cohorts_, seed_, tick_, kBirthPerMille,
                        kDeathPerMille, capacity);
  }
}

uint64_t Sim::state_hash() const {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, seed_);
  h = core::hash_mix(h, tick_);
  h = core::hash_mix(h, static_cast<uint64_t>(homes_));
  h = core::hash_mix(h, cohorts_.state_hash());
  return h;
}

}  // namespace astivale::sim
