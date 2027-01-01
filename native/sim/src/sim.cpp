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
      case CommandType::kAddFoodCapacity:
        services_.food_capacity =
            clamped_add(services_.food_capacity, c.amount); break;
      case CommandType::kAddHealthCapacity:
        services_.health_capacity =
            clamped_add(services_.health_capacity, c.amount); break;
      case CommandType::kAddEducationCapacity:
        services_.education_capacity =
            clamped_add(services_.education_capacity, c.amount); break;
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
    // External migration (plan 11.4), per district. Utility
    // delta = (U_d - 500) + employment-opportunity term, where
    // U_d comes from district needs s_k (plan 11.3): housing is
    // live (vacant share of capacity, 0 with no homes),
    // food/health/education from service coverage, the other
    // four needs neutral 500 until their systems exist. Employment opportunity (jobs vs 60% participation,
    // citywide until workplaces are per-district) maps to
    // [-500, 500] milliunits and stands in for the income part
    // of utility. Immigration scales with vacant capacity
    // (homes * 3 - population), allocated across districts
    // proportional to residents with exact total (floor shares,
    // leftover +1 in district order); an empty city gives all
    // vacant capacity to the founding district so settlers can
    // arrive. Rates are placeholders [GT], not benchmarks.
    const int64_t pop = population();
    const int64_t vacant = capacity > pop ? capacity - pop : 0;
    int64_t employment_milli = -500;
    if (pop > 0) {
      __int128 ratio = static_cast<__int128>(jobs_) * 1000 /
                       (static_cast<__int128>(pop) * 3 / 5 + 1);
      __int128 delta = (ratio - 1000) / 2;
      employment_milli = delta < -500 ? -500
                         : (delta > 500 ? 500
                                        : static_cast<int64_t>(delta));
    }
    // Food/health/education needs from live service coverage
    // (citywide capacity vs total population until services are
    // per-district; same coverage term for every district).
    const int64_t housing_milli = capacity > 0
        ? static_cast<int64_t>(static_cast<__int128>(vacant) * 1000 /
                               capacity)
        : 0;
    const DistrictNeeds needs =
        needs_from_services(housing_milli, services_, pop);
    const int64_t utility_delta =
        pop == 0 && homes_ > 0
            ? 250  // new town with homes attracts settlers
            : (district_utility_milli(needs) - 500) + employment_milli;
    std::vector<DistrictTotals> districts = district_totals(cohorts_);
    if (districts.empty()) districts.push_back({0, 0, 0});
    std::vector<int64_t> vacant_share(districts.size(), 0);
    if (pop > 0) {
      int64_t allocated = 0;
      for (size_t i = 0; i < districts.size(); ++i) {
        vacant_share[i] = static_cast<int64_t>(
            static_cast<__int128>(vacant) * districts[i].residents / pop);
        allocated += vacant_share[i];
      }
      for (size_t i = 0; allocated < vacant && i < districts.size(); ++i) {
        vacant_share[i] += 1;
        ++allocated;
      }
    } else {
      vacant_share[0] = vacant;
    }
    for (size_t i = 0; i < districts.size(); ++i) {
      external_migration(&cohorts_, seed_, tick_, districts[i].district,
                         vacant_share[i], utility_delta,
                         /*base_out_per_mille=*/20,
                         /*rho_per_mille=*/100);
    }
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
  h = core::hash_mix(h, static_cast<uint64_t>(services_.food_capacity));
  h = core::hash_mix(h, static_cast<uint64_t>(services_.health_capacity));
  h = core::hash_mix(h, static_cast<uint64_t>(services_.education_capacity));
  h = core::hash_mix(h, cohorts_.state_hash());
  return h;
}

}  // namespace astivale::sim
