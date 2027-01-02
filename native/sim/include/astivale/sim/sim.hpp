#pragma once
#include <cstdint>
#include <utility>
#include <vector>
#include "astivale/core/fixed.hpp"
#include "astivale/sim/budget.hpp"
#include "astivale/sim/cohorts.hpp"
#include "astivale/sim/construction.hpp"
#include "astivale/sim/expansion.hpp"
#include "astivale/sim/objectives.hpp"
#include "astivale/sim/placement.hpp"
#include "astivale/sim/roads.hpp"
#include "astivale/sim/zoning.hpp"

namespace astivale::sim {

enum class CommandType : uint32_t {
  kAddResidents = 1,
  kBuildHomes = 2,
  kAddJobs = 3,  // workplaces built/closed (amount may be negative)
  // Service capacity built/closed, residents served at full
  // coverage (plan 11.3 needs); amount may be negative.
  kAddFoodCapacity = 4,
  kAddHealthCapacity = 5,
  kAddEducationCapacity = 6,
  kAddLeisureCapacity = 7,
  kAddSafetyCapacity = 8,
  kAddTransportCapacity = 9,
  kAddGreenCapacity = 10,  // parks/green space (environment)
  // Citywide income-tax policy (ADR 0007 slice 2): amount is
  // the new rate in per mille, clamped to [0, 1000].
  kSetIncomeTaxPerMille = 11,
  // Maintenance (ADR 0006 slice 2): amount = money budget,
  // district honoured, spend capped at max(treasury, 0).
  kMaintainFood = 12,
  kMaintainHealth = 13,
  kMaintainEducation = 14,
  kMaintainLeisure = 15,
  kMaintainSafety = 16,
  kMaintainTransport = 17,
  kMaintainGreen = 18,
  // Citywide property-tax policy (ADR 0007 slice 7): amount
  // is milliunits per home per month, clamped [0, 50000]
  // (cap raised 10 -> 50/home in slice 8e, ADR 0026).
  kSetPropertyTaxMilliPerHome = 19,
  // Cancel a queued build (ADR 0008 slice 3): amount is the
  // construction row id; refund 3/4 of unbuilt cost.
  kCancelConstruction = 20,
  // Zone land (ADR 0009 slice 2): amount is the target
  // ceiling for that use in the district, clamped to
  // [0, kMaxZonedUnits]; raising a ceiling costs treasury
  // per added unit (partial when unaffordable), lowering
  // is free; built excess then abandons gradually with
  // salvage (slice 3), never instant eviction.
  kZoneResidential = 21,
  kZoneCommercial = 22,
  kZoneCivic = 23,
  // Utilities (ADR 0010 slice 2): amount may be negative
  // (demolition salvage); positive builds queue kinds 9/10.
  kAddPowerCapacity = 24,
  kAddWaterCapacity = 25,
  // Transit (ADR 0016 slice 2): amount may be negative
  // (demolition salvage); positive builds queue kind 11.
  kAddTransitCapacity = 26,
  // Road cells (ADR 0023 slice 2a): amount packs both
  // segment endpoints (x0 + 64*z0 + 4096*x1 + 262144*z1,
  // each 0..63) so the command log replays it without
  // cell fields; treasury pays kRoadCostPerCell per
  // fresh cell, partial paving when unaffordable, never
  // into deficit. Blocked segment mutates nothing.
  kPaveRoad = 27,
  // Unpave one road cell: amount = x + 64*z; no refund.
  kDemolishRoad = 28,
  // Found next expansion district (ADR 0026 slice 2):
  // amount unused (must be 0), district field must equal
  // the expected new id, so a stale double-tap or replayed
  // log fails closed instead of founding twice.
  kFoundDistrict = 29,
};

// ADR 0023 slice 2a endpoint packing (see kPaveRoad).
inline int64_t pack_road_segment(int64_t x0, int64_t z0,
                                 int64_t x1, int64_t z1) {
  return x0 + 64 * z0 + 4096 * x1 + 262144 * z1;
}

struct Command {
  uint64_t tick = 0;
  CommandType type = CommandType::kAddResidents;
  int64_t amount = 0;
  int32_t district = 0;  // target district (all types, ADR 0004)
  // ADR 0021 slice 2b: placement cell for positive builds;
  // -1/-1 = district-wide (default), else both 0..63 and
  // the cell is reserved until construction finishes.
  int32_t cell_x = -1;
  int32_t cell_z = -1;
};

// Deterministic aggregate sim: authoritative population state is the
// cohort table (snapshot v2, docs/SNAPSHOT_V2.md); population() is
// derived, never stored. Pending commands are not part of a
// snapshot; the caller re-enqueues future commands from the log.
class Sim {
 public:
  explicit Sim(uint64_t seed) : seed_(seed) {}
  // Restore from a verified snapshot (save load, v5 district
  // table). Rows failing invariants are dropped whole (fail
  // closed: a corrupt table never partially restores).
  static Sim restore(uint64_t seed, uint64_t tick, CohortTable cohorts,
                     DistrictTable districts, int64_t treasury = 0,
                     int64_t income_tax_per_mille = 100,
                     int64_t property_tax_milli_per_home = 1000,
                     ConstructionQueue construction = {},
                     ZoningTable zoning = {},
                     PlacementGrid placement = PlacementGrid(0),
                     std::vector<PlacedBuilding> registry = {},
                     RoadGrid roads = RoadGrid(0),
                     int64_t objectives_paid = 0) {
    Sim sim(seed);
    sim.tick_ = tick;
    sim.cohorts_ = std::move(cohorts);
    if (districts.invariants_hold())
      sim.districts_ = std::move(districts);
    sim.treasury_ = treasury > kMaxBalance ? kMaxBalance
                    : (treasury < -kMaxBalance ? -kMaxBalance
                                               : treasury);
    sim.income_tax_per_mille_ =
        income_tax_per_mille < 0 ? 0
        : (income_tax_per_mille > 1000 ? 1000
                                       : income_tax_per_mille);
    sim.property_tax_milli_per_home_ =
        property_tax_milli_per_home < 0 ? 0
        : (property_tax_milli_per_home > 50000
               ? 50000
               : property_tax_milli_per_home);
    if (construction.invariants_hold())
      sim.construction_ = std::move(construction);
    if (zoning.invariants_hold())
      sim.zoning_ = std::move(zoning);
    sim.placement_ = std::move(placement);
    // Fail closed: an inconsistent registry restores empty
    // (hash check then rejects a corrupt snapshot load).
    if (registry_consistent(registry, sim.placement_))
      sim.registry_ = std::move(registry);
    // Fail closed: roads never overlap a building cell.
    // A shorter road grid (pre-v19 migration) pads empty
    // districts; a longer one is rejected whole.
    if (roads.district_count() <
        sim.placement_.district_count()) {
      std::vector<uint64_t> w(
          static_cast<size_t>(
              sim.placement_.district_count()) *
              (kPlacementCellsPerDistrict / 64),
          0);
      const auto& ow = roads.words();
      for (size_t i = 0; i < ow.size(); ++i) w[i] = ow[i];
      roads = RoadGrid::from_words(
          sim.placement_.district_count(), std::move(w));
    }
    if (roads.district_count() ==
        sim.placement_.district_count()) {
      bool overlap = false;
      for (int64_t d = 0;
           d < roads.district_count() && !overlap; ++d)
        for (int64_t z = 0; z < kPlacementCellsPerSide && !overlap;
             ++z)
          for (int64_t x = 0; x < kPlacementCellsPerSide; ++x)
            if (roads.is_road(d, x, z) &&
                (sim.placement_.occupied(d, x, z) ||
                 sim.placement_.reserved(d, x, z))) {
              overlap = true;
              break;
            }
      if (!overlap) sim.roads_ = std::move(roads);
    }
    sim.objectives_paid_ =
        objectives_paid < 0 ? 0
        : (objectives_paid > kObjectiveCount
               ? kObjectiveCount
               : objectives_paid);
    return sim;
  }
  // Scalar restore: pre-v5 snapshot migration path only
  // (synthesises the founding district-0 row; see snapshot.hpp).
  static Sim restore(uint64_t seed, uint64_t tick, CohortTable cohorts,
                     int64_t homes, int64_t jobs = 0,
                     DistrictServices services = {}) {
    DistrictTable districts;
    districts.append_row(0);
    auto nonneg = [](int64_t v) { return v > 0 ? v : int64_t{0}; };
    districts.homes[0] = nonneg(homes);
    districts.jobs[0] = nonneg(jobs);
    districts.food_capacity[0] = nonneg(services.food_capacity);
    districts.health_capacity[0] = nonneg(services.health_capacity);
    districts.education_capacity[0] =
        nonneg(services.education_capacity);
    districts.leisure_capacity[0] = nonneg(services.leisure_capacity);
    districts.safety_capacity[0] = nonneg(services.safety_capacity);
    districts.transport_capacity[0] =
        nonneg(services.transport_capacity);
    districts.green_capacity[0] = nonneg(services.green_capacity);
    districts.power_capacity[0] =
        districts.homes[0] + districts.jobs[0];
    districts.water_capacity[0] = districts.power_capacity[0];
    ZoningTable zoning;
    zoning.rows.push_back(
        {0, {districts.homes[0] > kMaxZonedUnits
                 ? kMaxZonedUnits
                 : districts.homes[0],
             districts.jobs[0] > kMaxZonedUnits
                 ? kMaxZonedUnits
                 : districts.jobs[0],
             0}});
    return restore(seed, tick, std::move(cohorts),
                   std::move(districts), 0, 100, 1000,
                   ConstructionQueue{}, std::move(zoning));
  }
  // Scalar restore: v1 snapshot migration path only (synthesises the
  // founding cohort; see snapshot.hpp decode).
  static Sim restore(uint64_t seed, uint64_t tick, int64_t population,
                     int64_t homes) {
    CohortTable cohorts;
    cohorts.resize(1);
    cohorts.residents[0] = population > 0 ? population : 0;
    cohorts.employed[0] = cohorts.residents[0] * 3 / 5;
    return restore(seed, tick, std::move(cohorts), homes);
  }
  uint64_t seed() const { return seed_; }
  void enqueue(Command c) { pending_.push_back(c); }
  void tick();
  uint64_t tick_count() const { return tick_; }
  int64_t population() const { return cohorts_.total_residents(); }
  // Citywide totals are derived sums over districts (ADR 0004).
  int64_t homes() const { return districts_.total_homes(); }
  int64_t jobs() const { return districts_.total_jobs(); }
  DistrictServices services() const {
    return districts_.total_services();
  }
  const DistrictTable& districts() const { return districts_; }
  int64_t power_capacity() const {
    __int128 t = 0;
    for (int64_t v : districts_.power_capacity) t += v;
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  int64_t water_capacity() const {
    __int128 t = 0;
    for (int64_t v : districts_.water_capacity) t += v;
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  // Funded builds under construction (ADR 0008 slice 2):
  // capacity lands monthly, never instantly.
  const ConstructionQueue& construction_queue() const {
    return construction_;
  }
  int64_t queued_units() const {
    return construction_.queued_units();
  }
  // Zoned ceilings per district/use (ADR 0009 slice 2).
  const ZoningTable& zoning() const { return zoning_; }
  // Cell placement markers (ADR 0021 slice 2b).
  const PlacementGrid& placement() const { return placement_; }
  // Completed placed buildings (ADR 0022 slice 4b-ii).
  const std::vector<PlacedBuilding>& placed_registry() const {
    return registry_;
  }
  // Road cells (ADR 0023): in state_hash and persisted
  // by snapshot v19 AVRD (slice 2b). District count
  // always tracks the placement grid's.
  const RoadGrid& roads() const { return roads_; }
  int64_t employed() const {
    int64_t t = 0;
    for (int64_t v : cohorts_.employed) t += v;
    return t;
  }
  // Total monthly wage income, Q32.32 raw (saturated sum).
  int64_t total_income_raw() const {
    __int128 t = 0;
    for (int64_t v : cohorts_.income) t += v;
    return t > INT64_MAX ? INT64_MAX : static_cast<int64_t>(t);
  }
  const CohortTable& cohorts() const { return cohorts_; }
  // City budget state (ADR 0007 slice 2): treasury balance
  // (negative = deficit), income-tax policy, and the most
  // recent monthly figures (reporting only, not hashed).
  int64_t treasury() const { return treasury_; }
  int64_t income_tax_per_mille() const {
    return income_tax_per_mille_;
  }
  int64_t property_tax_milli_per_home() const {
    return property_tax_milli_per_home_;
  }
  const BudgetMonth& last_budget() const { return last_budget_; }
  // ADR 0020 slice 5b: objectives-paid high-water mark
  // (persisted snapshot v20 AVOB, in state_hash) and the
  // most recent month's grant (reporting only, not hashed).
  int64_t objectives_paid() const { return objectives_paid_; }
  int64_t last_objective_grant() const {
    return last_objective_grant_;
  }
  // Most recent construction outcome (reporting only, not
  // hashed): requested vs built so an unaffordable build's
  // shortfall is visible to UI/log, never silent.
  struct ConstructionReport {
    CommandType type = CommandType::kBuildHomes;
    int32_t district = 0;
    int64_t requested = 0;
    int64_t built = 0;
    int64_t spent = 0;
    int64_t refund = 0;  // salvage on demolition, slice 6
    int64_t queued = 0;  // funded units enqueued (ADR 0008)
  };
  const ConstructionReport& last_construction() const {
    return last_construction_;
  }
  // Most recent month's dezone abandonment (ADR 0009 slice
  // 3, reporting only, not hashed): units removed across
  // districts and salvage refunded to the treasury.
  struct AbandonmentReport {
    int64_t units = 0;
    int64_t refund = 0;
  };
  const AbandonmentReport& last_abandonment() const {
    return last_abandonment_;
  }
  // Most recent expansion outcome (ADR 0026 slice 2,
  // reporting only, not hashed): founded id + exact cost,
  // or refusal reason (1 id mismatch/amount, 2 population
  // gate or cap, 3 unaffordable, 4 no founding district).
  struct ExpansionReport {
    int32_t district = -1;
    int64_t cost = 0;
    int64_t reason = 0;  // 0 = founded
  };
  const ExpansionReport& last_expansion() const {
    return last_expansion_;
  }
  uint64_t state_hash() const;

 private:
  uint64_t seed_;
  uint64_t tick_ = 0;
  CohortTable cohorts_;
  DistrictTable districts_;  // homes/jobs/services per district
  ConstructionQueue construction_;
  ZoningTable zoning_;
  PlacementGrid placement_{0};
  std::vector<PlacedBuilding> registry_;
  RoadGrid roads_{0};
  // Grow the road grid alongside the placement grid,
  // preserving existing words; false past the AVPL cap.
  bool ensure_roads(int64_t district) {
    if (district < 0 || district >= kMaxPlacementDistricts)
      return false;
    if (district < roads_.district_count()) return true;
    const int64_t want = district + 1;
    std::vector<uint64_t> w(
        static_cast<size_t>(want) *
            (kPlacementCellsPerDistrict / 64),
        0);
    const auto& ow = roads_.words();
    for (size_t i = 0; i < ow.size(); ++i) w[i] = ow[i];
    roads_ = RoadGrid::from_words(want, std::move(w));
    return roads_.district_count() == want;
  }
  // Grow the placement grid to cover a district id,
  // preserving existing words; false past the AVPL cap.
  bool ensure_placement(int64_t district) {
    if (district < 0 || district >= kMaxPlacementDistricts)
      return false;
    if (district < placement_.district_count())
      return ensure_roads(district);
    const int64_t want = district + 1;
    std::vector<uint64_t> w(
        static_cast<size_t>(want) *
            PlacementGrid::words_per_district(),
        0);
    std::vector<uint64_t> r = w;
    const auto& ow = placement_.words();
    const auto& orr = placement_.reserved_words();
    for (size_t i = 0; i < ow.size(); ++i) w[i] = ow[i];
    for (size_t i = 0; i < orr.size(); ++i) r[i] = orr[i];
    placement_ = PlacementGrid::from_words(
        want, std::move(w), std::move(r));
    return placement_.district_count() == want &&
           ensure_roads(district);
  }
  int64_t treasury_ = kFoundingTreasury;
  int64_t income_tax_per_mille_ = 100;
  int64_t property_tax_milli_per_home_ = 1000;
  BudgetMonth last_budget_;
  int64_t objectives_paid_ = 0;
  int64_t last_objective_grant_ = 0;
  ConstructionReport last_construction_;
  AbandonmentReport last_abandonment_;
  ExpansionReport last_expansion_;
  std::vector<Command> pending_;
};

}  // namespace astivale::sim
