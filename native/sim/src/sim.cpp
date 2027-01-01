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
        // Residents join the first cohort of the target district;
        // a new district appends one cohort (append order is
        // command order, deterministic). Negative district is a
        // corrupt command: ignored. Removing from a district that
        // does not exist creates nothing.
        if (c.district < 0) break;
        size_t idx = cohorts_.size();
        for (size_t i = 0; i < cohorts_.size(); ++i)
          if (cohorts_.district[i] == c.district) { idx = i; break; }
        if (idx == cohorts_.size()) {
          if (c.amount <= 0) break;
          cohorts_.district.push_back(c.district);
          cohorts_.residents.push_back(0);
          cohorts_.employed.push_back(0);
          cohorts_.income.push_back(0);
        }
        int64_t after = clamped_add(cohorts_.residents[idx], c.amount);
        cohorts_.residents[idx] = after;
        if (cohorts_.employed[idx] > after)
          cohorts_.employed[idx] = after;
        break;
      }
      case CommandType::kBuildHomes:
        homes_ = clamped_add(homes_, c.amount); break;
      case CommandType::kAddJobs:
        jobs_ = clamped_add(jobs_, c.amount); break;
    }
  }
  pending_.swap(rest);
  // Monthly demographic step over cohorts, housing-capped. Integer
  // only; seed/tick-keyed stochastic rounding (cohorts.hpp).
  if (tick_ % 3600 == 0) {
    const int64_t capacity = homes_ > 0 ? homes_ * 3 : -1;
    if (population() > 0)
      cohort_monthly_step(&cohorts_, seed_, tick_, kBirthPerMille,
                          kDeathPerMille, capacity);
    // External migration (plan 11.4) for the founding district.
    // Utility placeholder until services drive U_d: employment
    // opportunity vs 60% participation, mapped to [-500, 500]
    // milliunits (jobs covering participation => neutral 0,
    // no jobs => -500, double coverage => +500). Immigration
    // scales with vacant capacity, so an empty city with homes
    // still receives its first residents; with no homes nobody
    // arrives and residents drift away. Rates are placeholders
    // [GT] to tune against the vertical slice, not benchmarks.
    const int64_t pop = population();
    int64_t utility_milli = -500;
    if (pop > 0) {
      __int128 ratio = static_cast<__int128>(jobs_) * 1000 /
                       (static_cast<__int128>(pop) * 3 / 5 + 1);
      __int128 delta = (ratio - 1000) / 2;
      utility_milli = delta < -500 ? -500
                      : (delta > 500 ? 500 : static_cast<int64_t>(delta));
    } else if (homes_ > 0) {
      utility_milli = 250;  // new town with homes attracts settlers
    }
    const int64_t vacant = capacity > pop ? capacity - pop : 0;
    external_migration(&cohorts_, seed_, tick_, /*district=*/0, vacant,
                       utility_milli, /*base_out_per_mille=*/20,
                       /*rho_per_mille=*/100);
    // Employment follows workplaces (60% participation placeholder
    // until age bands drive it): exact conservation, deterministic.
    // No jobs => employed falls to 0 at the monthly step.
    if (population() > 0) {
      assign_employment(&cohorts_, jobs_, 600);
      // Wage income follows employment (placeholder 1500
      // units/worker/month until sector wages land, plan 11.4).
      assign_income(&cohorts_, int64_t{1500} << core::Fixed::kFracBits);
    }
  }
}

uint64_t Sim::state_hash() const {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, seed_);
  h = core::hash_mix(h, tick_);
  h = core::hash_mix(h, static_cast<uint64_t>(homes_));
  h = core::hash_mix(h, static_cast<uint64_t>(jobs_));
  h = core::hash_mix(h, cohorts_.state_hash());
  return h;
}

}  // namespace astivale::sim
