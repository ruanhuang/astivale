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
// Base demographic rates; per-district health/education
// coverage modulates them (docs/DEMOGRAPHY.md).
constexpr int64_t kBirthPerMille = 11;
constexpr int64_t kDeathPerMille = 8;
}  // namespace

void Sim::tick() {
  ++tick_;
  std::vector<Command> rest;
  // ADR 0026 guard: districts past the founding pair
  // (0/1) must be founded via kFoundDistrict before any
  // build/zone/road command may touch them;
  // otherwise a stale palette target or replayed log
  // would auto-create land and bypass the expansion
  // gate + cost. Founding pair keeps auto-create so
  // new-city seeding is unchanged.
  auto district_open = [this](int32_t d) {
    return d <= 1 ||
           districts_.find(d) != districts_.size();
  };
  for (const Command& c : pending_) {
    if (c.tick > tick_) { rest.push_back(c); continue; }
    switch (c.type) {
      case CommandType::kSetIncomeTaxPerMille: {
        if (c.district < 0) break;  // corrupt command
        income_tax_per_mille_ =
            c.amount < 0 ? 0 : (c.amount > 1000 ? 1000 : c.amount);
        break;
      }
      case CommandType::kSetPropertyTaxMilliPerHome: {
        if (c.district < 0) break;  // corrupt command
        property_tax_milli_per_home_ =
            c.amount < 0 ? 0 : (c.amount > 50000 ? 50000 : c.amount);
        break;
      }
      case CommandType::kMaintainFood:
      case CommandType::kMaintainHealth:
      case CommandType::kMaintainEducation:
      case CommandType::kMaintainLeisure:
      case CommandType::kMaintainSafety:
      case CommandType::kMaintainTransport:
      case CommandType::kMaintainGreen: {
        // Maintenance spends from the treasury, capped at
        // max(treasury, 0): upkeep alone may drive a deficit
        // (ADR 0006 slice 2). Unknown district / non-positive
        // budget creates and spends nothing.
        if (c.district < 0 || c.amount <= 0) break;
        const size_t idx = districts_.find(c.district);
        if (idx == districts_.size()) break;
        const int svc =
            static_cast<int>(c.type) -
            static_cast<int>(CommandType::kMaintainFood);
        const DistrictServices built = districts_.services_of(idx);
        const int64_t caps[7] = {
            built.food_capacity, built.health_capacity,
            built.education_capacity, built.leisure_capacity,
            built.safety_capacity, built.transport_capacity,
            built.green_capacity};
        const int64_t budget =
            c.amount < (treasury_ > 0 ? treasury_ : 0)
                ? c.amount
                : (treasury_ > 0 ? treasury_ : 0);
        const MaintenanceResult r = apply_maintenance(
            districts_.condition[idx].v[svc], caps[svc], budget);
        if (r.applied) {
          districts_.condition[idx].v[svc] = r.condition_after;
          treasury_ -= r.spent;
        }
        break;
      }
      case CommandType::kCancelConstruction: {
        if (c.district < 0 || c.amount <= 0) break;
        const ConstructionCancel cancelled =
            construction_.cancel(
                static_cast<uint64_t>(c.amount));
        if (!cancelled.applied) break;
        if (cancelled.cell_x >= 0) {
          // Slice 5b: release the whole footprint rect,
          // size derived from persisted kind (no save change).
          const auto fp = footprint_for_kind(cancelled.kind);
          if (fp)
            placement_.release_rect(cancelled.district,
                                    cancelled.cell_x,
                                    cancelled.cell_z, fp->width,
                                    fp->depth);
          else
            placement_.release_reserved(cancelled.district,
                                        cancelled.cell_x,
                                        cancelled.cell_z);
        }
        const int64_t refund = cancellation_refund(
            cancelled.kind, cancelled.units_unbuilt);
        __int128 balance =
            static_cast<__int128>(treasury_) + refund;
        treasury_ = balance > kMaxBalance
                        ? kMaxBalance
                        : static_cast<int64_t>(balance);
        last_construction_ = {
            c.type,
            static_cast<int32_t>(cancelled.district), c.amount,
            cancelled.units_done, 0, refund,
            -cancelled.units_unbuilt};
        break;
      }
      case CommandType::kZoneResidential:
      case CommandType::kZoneCommercial:
      case CommandType::kZoneCivic: {
        // ADR 0009 slice 2: amount = target ceiling. Raising
        // costs zone_unit_cost per added unit, partial when
        // unaffordable (exact spend, never deficit); lowering
        // is free, built capacity stays (abandonment slice 3).
        // A zero-affordable raise creates no rows.
        if (c.district < 0 || !district_open(c.district))
          break;
        const int use = static_cast<int>(c.type) -
                        static_cast<int>(
                            CommandType::kZoneResidential);
        const int64_t target =
            c.amount < 0 ? 0
            : (c.amount > kMaxZonedUnits ? kMaxZonedUnits
                                         : c.amount);
        const int64_t current =
            zoning_.ceilings_of(c.district)[use];
        if (target == current) break;
        if (target < current) {
          zoning_.rows[zoning_.ensure(c.district)]
              .ceilings[use] = target;
          last_construction_ = {c.type, c.district, target,
                                target - current, 0, 0, 0};
          break;
        }
        const ZoneQuote q =
            zone_quote(use, target - current, treasury_);
        if (q.zoned == 0) {
          last_construction_ = {c.type, c.district, target,
                                0, 0, 0, 0};
          break;
        }
        treasury_ -= q.spent;
        zoning_.rows[zoning_.ensure(c.district)]
            .ceilings[use] = current + q.zoned;
        if (districts_.find(c.district) == districts_.size())
          districts_.append_row(c.district);
        last_construction_ = {c.type, c.district, target,
                              q.zoned, q.spent, 0, 0};
        break;
      }
      case CommandType::kPaveRoad: {
        // ADR 0023 slice 2a: amount packs both endpoints.
        // Blocked/invalid mutates nothing (report
        // requested=-1); unaffordable paves a prefix,
        // exact spend, never into deficit.
        if (c.district < 0 || !district_open(c.district) ||
            c.amount < 0 ||
            c.amount >= 64 * 64 * 64 * 64)
          break;
        const int64_t x0 = c.amount % 64;
        const int64_t z0 = (c.amount / 64) % 64;
        const int64_t x1 = (c.amount / 4096) % 64;
        const int64_t z1 = (c.amount / 262144) % 64;
        if (!ensure_placement(c.district) ||
            !ensure_roads(c.district))
          break;
        const auto fresh = roads_.quote_segment(
            placement_, c.district, x0, z0, x1, z1);
        if (!fresh) {
          last_construction_ = {c.type, c.district, -1, 0,
                                0, 0, 0};
          break;
        }
        const int64_t affordable =
            treasury_ > 0 ? treasury_ / kRoadCostPerCell : 0;
        const auto paved = roads_.add_segment_upto(
            placement_, c.district, x0, z0, x1, z1,
            affordable);
        const int64_t n = paved ? *paved : 0;
        const int64_t spent = n * kRoadCostPerCell;
        treasury_ -= spent;
        last_construction_ = {c.type, c.district, *fresh, n,
                              spent, 0, 0};
        break;
      }
      case CommandType::kDemolishRoad: {
        if (c.district < 0 || c.amount < 0 ||
            c.amount >= 64 * 64)
          break;
        const bool removed = roads_.remove_cell(
            c.district, c.amount % 64, (c.amount / 64) % 64);
        last_construction_ = {c.type, c.district, 1,
                              removed ? -1 : 0, 0, 0, 0};
        break;
      }
      case CommandType::kFoundDistrict: {
        // ADR 0026 slice 2: found exactly the next district
        // id when the pure quote is eligible + affordable;
        // every refusal mutates nothing but the report.
        if (districts_.size() == 0) {
          last_expansion_ = {c.district, 0, 4};
          break;
        }
        int64_t max_id = -1;
        for (int32_t d : districts_.district)
          if (d > max_id) max_id = d;
        const int64_t next_id = max_id + 1;
        // Quote count: founding pair is the floor, so a
        // migrated single-district city founding district 1
        // pays the district-2 price/gate, never free land.
        const int64_t count =
            next_id < 2 ? 2 : next_id;
        const ExpansionQuote q = expansion_quote(
            count, population(), treasury_);
        if (c.amount != 0 || c.district != next_id) {
          last_expansion_ = {c.district, q.cost, 1};
          break;
        }
        if (!q.eligible) {
          last_expansion_ = {c.district, q.cost, 2};
          break;
        }
        if (!q.affordable) {
          last_expansion_ = {c.district, q.cost, 3};
          break;
        }
        if (!ensure_placement(next_id)) {
          last_expansion_ = {c.district, q.cost, 2};
          break;
        }
        treasury_ -= q.cost;
        districts_.append_row(
            static_cast<int32_t>(next_id));
        last_expansion_ = {c.district, q.cost, 0};
        break;
      }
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
          cohorts_.append_row(c.district);
        }
        int64_t after = clamped_add(cohorts_.residents[idx], c.amount);
        cohorts_.residents[idx] = after;
        if (cohorts_.employed[idx] > after)
          cohorts_.employed[idx] = after;
        break;
      }
      case CommandType::kBuildHomes:
      case CommandType::kAddJobs:
      case CommandType::kAddFoodCapacity:
      case CommandType::kAddHealthCapacity:
      case CommandType::kAddEducationCapacity:
      case CommandType::kAddLeisureCapacity:
      case CommandType::kAddSafetyCapacity:
      case CommandType::kAddTransportCapacity:
      case CommandType::kAddGreenCapacity:
      case CommandType::kAddPowerCapacity:
      case CommandType::kAddWaterCapacity:
      case CommandType::kAddTransitCapacity: {
        // Built state honours the command district (ADR 0004);
        // negative district is corrupt: ignored. A new district
        // row appears only on a positive build, so closing
        // something that does not exist creates nothing.
        if (c.district < 0) break;
        if (!district_open(c.district)) {
          last_construction_ = {c.type, c.district,
                                c.amount, 0, 0, 0, 0};
          break;
        }
        // Construction costs (ADR 0007 slice 3): positive
        // builds spend treasury, partial when unaffordable;
        // demolition refunds salvage (slice 6). A build that
        // can afford zero units creates no district row.
        const int kind =
            c.type == CommandType::kBuildHomes ? 0
            : c.type == CommandType::kAddJobs ? 1
            : c.type == CommandType::kAddPowerCapacity ? 9
            : c.type == CommandType::kAddWaterCapacity ? 10
            : c.type == CommandType::kAddTransitCapacity ? 11
            : 2 + (static_cast<int>(c.type) -
                   static_cast<int>(
                       CommandType::kAddFoodCapacity));
        int64_t effective = c.amount;
        if (c.amount > 0) {
          // ADR 0008 slice 2: funded units are queued and
          // land over build_months; treasury is spent up
          // front, capacity is NOT instant. Enqueue first so
          // a rejected row spends nothing (fail closed). The
          // district row appears now (empty) so summaries and
          // migration see the district under construction.
          const ConstructionQuote q =
              construction_quote(kind, c.amount, treasury_);
          if (q.built == 0) {
            last_construction_ = {c.type, c.district, c.amount,
                                  0, 0, 0, 0};
            break;
          }
          // ADR 0021 slices 2b+5b: a placed build reserves
          // its whole footprint rect (1x1 homes/jobs, 2x2
          // services/utilities [GT]) before enqueue; any
          // occupied/reserved/edge cell fails closed with
          // no spend. Unplaced keeps district-wide build.
          const bool placed =
              c.cell_x >= 0 || c.cell_z >= 0;
          const auto fp = footprint_for_kind(kind);
          if (placed &&
              (!fp || !ensure_placement(c.district) ||
               !placement_.reserve_rect(c.district, c.cell_x,
                                        c.cell_z, fp->width,
                                        fp->depth))) {
            last_construction_ = {c.type, c.district, c.amount,
                                  0, 0, 0, 0};
            break;
          }
          const uint64_t row_id = construction_.enqueue(
              c.district, kind, q.built, c.cell_x, c.cell_z);
          if (row_id == 0) {
            if (placed && fp)
              placement_.release_rect(c.district, c.cell_x,
                                      c.cell_z, fp->width,
                                      fp->depth);
            last_construction_ = {c.type, c.district, c.amount,
                                  0, 0, 0, 0};
            break;
          }
          treasury_ -= q.spent;
          last_construction_ = {c.type, c.district, c.amount,
                                0, q.spent, 0, q.built};
          if (districts_.find(c.district) == districts_.size())
            districts_.append_row(c.district);
          break;
        }
        // Demolish-at-cell (ADR 0021 slices 4c+5b): a
        // placed demolition must name a fully occupied
        // footprint rect, else fail closed (no capacity
        // change, no salvage). Rect frees only when units
        // actually demolished (below).
        const bool demolish_cell =
            c.cell_x >= 0 || c.cell_z >= 0;
        const auto dfp = footprint_for_kind(kind);
        if (demolish_cell &&
            (!dfp || !placement_.rect_occupied(
                         c.district, c.cell_x, c.cell_z,
                         dfp->width, dfp->depth))) {
          last_construction_ = {c.type, c.district, c.amount,
                                0, 0, 0, 0};
          break;
        }
        size_t idx = districts_.find(c.district);
        if (idx == districts_.size()) {
          if (effective <= 0) break;
          idx = districts_.append_row(c.district);
        }
        int64_t* field = &districts_.homes[idx];
        if (c.type == CommandType::kAddJobs)
          field = &districts_.jobs[idx];
        else if (c.type == CommandType::kAddFoodCapacity)
          field = &districts_.food_capacity[idx];
        else if (c.type == CommandType::kAddHealthCapacity)
          field = &districts_.health_capacity[idx];
        else if (c.type == CommandType::kAddEducationCapacity)
          field = &districts_.education_capacity[idx];
        else if (c.type == CommandType::kAddLeisureCapacity)
          field = &districts_.leisure_capacity[idx];
        else if (c.type == CommandType::kAddSafetyCapacity)
          field = &districts_.safety_capacity[idx];
        else if (c.type == CommandType::kAddTransportCapacity)
          field = &districts_.transport_capacity[idx];
        else if (c.type == CommandType::kAddGreenCapacity)
          field = &districts_.green_capacity[idx];
        else if (c.type == CommandType::kAddPowerCapacity)
          field = &districts_.power_capacity[idx];
        else if (c.type == CommandType::kAddWaterCapacity)
          field = &districts_.water_capacity[idx];
        else if (c.type == CommandType::kAddTransitCapacity)
          field = &districts_.transit_capacity[idx];
        const int64_t before_field = *field;
        *field = clamped_add(*field, effective);
        if (effective < 0) {
          // Salvage on actually-demolished units only.
          const int64_t demolished = before_field - *field;
          const int64_t refund = salvage_refund(kind, demolished);
          __int128 balance =
              static_cast<__int128>(treasury_) + refund;
          treasury_ = balance > kMaxBalance
                          ? kMaxBalance
                          : static_cast<int64_t>(balance);
          if (demolish_cell && demolished > 0 && dfp) {
            placement_.clear_rect(c.district, c.cell_x,
                                  c.cell_z, dfp->width,
                                  dfp->depth);
            // Registry entry at this anchor is gone with
            // the building (ADR 0022 slice 4b-ii).
            registry_.erase(
                std::remove_if(
                    registry_.begin(), registry_.end(),
                    [&](const PlacedBuilding& b) {
                      return b.district == c.district &&
                             b.cell_x == c.cell_x &&
                             b.cell_z == c.cell_z;
                    }),
                registry_.end());
          }
          last_construction_ = {c.type, c.district, c.amount,
                                -demolished, 0, refund};
        }
        break;
      }
    }
  }
  pending_.swap(rest);
  // Monthly demographic step over cohorts, housing-capped. Integer
  // only; seed/tick-keyed stochastic rounding (cohorts.hpp).
  if (tick_ % 3600 == 0) {
    last_abandonment_ = AbandonmentReport{};
    // Deficit austerity (ADR 0007 slice 5) reads the treasury
    // at month entry, before this month's budget step.
    const int64_t austerity = deficit_austerity_milli(treasury_);
    // Service condition decay (ADR 0006 slice 2): built
    // services wear monthly before needs/demography read
    // effective coverage; unbuilt services stay as-built.
    for (size_t i = 0; i < districts_.size(); ++i) {
      const DistrictServices built = districts_.services_of(i);
      const int64_t caps[7] = {
          built.food_capacity, built.health_capacity,
          built.education_capacity, built.leisure_capacity,
          built.safety_capacity, built.transport_capacity,
          built.green_capacity};
      for (int svc = 0; svc < 7; ++svc)
        if (caps[svc] > 0)
          districts_.condition[i].v[svc] = condition_after_month(
              districts_.condition[i].v[svc], svc);
    }
    // Construction completions (ADR 0008 slice 2) land after
    // condition decay of existing stock (new capacity does
    // not wear in its completion month) and before
    // demography/needs/migration read capacity.
    {
      const ConstructionAdvance adv =
          construction_.advance_month();
      if (adv.applied)
        for (const ConstructionCompletion& done :
             adv.completions) {
          if (done.finished && done.cell_x >= 0) {
            const auto fp = footprint_for_kind(done.kind);
            if (fp &&
                placement_.complete_rect(done.district,
                                         done.cell_x, done.cell_z,
                                         fp->width, fp->depth)) {
              // Record ownership for dezone abandonment
              // (ADR 0022 slice 4b-ii); replace any stale
              // entry at the anchor defensively.
              registry_.erase(
                  std::remove_if(
                      registry_.begin(), registry_.end(),
                      [&](const PlacedBuilding& b) {
                        return b.district == done.district &&
                               b.cell_x == done.cell_x &&
                               b.cell_z == done.cell_z;
                      }),
                  registry_.end());
              registry_.push_back({done.district, done.kind,
                                   done.cell_x, done.cell_z,
                                   static_cast<int64_t>(tick_),
                                   done.auto_built});
            }
          }
          if (done.units <= 0) continue;
          size_t idx = districts_.find(
              static_cast<int32_t>(done.district));
          if (idx == districts_.size())
            idx = districts_.append_row(
                static_cast<int32_t>(done.district));
          int64_t* field = &districts_.homes[idx];
          if (done.kind == 1) field = &districts_.jobs[idx];
          else if (done.kind == 2)
            field = &districts_.food_capacity[idx];
          else if (done.kind == 3)
            field = &districts_.health_capacity[idx];
          else if (done.kind == 4)
            field = &districts_.education_capacity[idx];
          else if (done.kind == 5)
            field = &districts_.leisure_capacity[idx];
          else if (done.kind == 6)
            field = &districts_.safety_capacity[idx];
          else if (done.kind == 7)
            field = &districts_.transport_capacity[idx];
          else if (done.kind == 8)
            field = &districts_.green_capacity[idx];
          else if (done.kind == 9)
            field = &districts_.power_capacity[idx];
          else if (done.kind == 10)
            field = &districts_.water_capacity[idx];
          else if (done.kind == 11)
            field = &districts_.transit_capacity[idx];
          *field = clamped_add(*field, done.units);
        }
    }
    const int64_t total_homes = homes();
    const int64_t capacity = total_homes > 0 ? total_homes * 3 : -1;
    if (population() > 0) {
      // Needs-driven demography: each district's effective
      // (staffed) health/education coverage modulates its
      // birth/death multipliers (cohorts.hpp). Staffing reads
      // employed as of month entry, like migration below.
      std::vector<DistrictDemography> rates;
      for (const DistrictTotals& t : district_totals(cohorts_)) {
        const size_t row = districts_.find(t.district);
        const DistrictServices svc =
            row < districts_.size() ? districts_.services_of(row)
                                    : DistrictServices{};
        const DistrictStaffing staffing =
            service_staffing_of(svc, t.employed);
        const DistrictCondition cond =
            row < districts_.size() ? districts_.condition_of(row)
                                    : DistrictCondition{};
        const int64_t d_homes =
            row < districts_.size() ? districts_.homes[row] : 0;
        const int64_t d_jobs =
            row < districts_.size() ? districts_.jobs[row] : 0;
        rates.push_back(
            {t.district,
             demographic_multipliers_for(
                 effective_coverage_milli(svc.health_capacity,
                                          t.residents,
                                          staffing.health, cond.v[1],
                                          austerity),
                 effective_coverage_milli(svc.education_capacity,
                                          t.residents,
                                          staffing.education,
                                          cond.v[2], austerity),
                 pollution_reading(d_homes, d_jobs,
                                   svc.green_capacity,
                                   t.residents)
                     .pollution_milli)});
      }
      cohort_monthly_step(&cohorts_, seed_, tick_, kBirthPerMille,
                          kDeathPerMille, capacity, &rates);
      // Aging between age bands (ADR 0005 slice 4), exact
      // conservation; runs before migration/employment so
      // participation sees the aged mix.
      cohort_age_transition(&cohorts_, seed_, tick_);
    }
    // External migration (plan 11.4), per district with real
    // per-district state (ADR 0004): utility delta = (U_d - 500)
    // + employment-opportunity term, where U_d is the
    // resident-weighted average over income bands present
    // (ADR 0005 slice 2b) of sum_k w_k(band) * s_k, s_k from
    // district needs s_k (plan 11.3): housing from district
    // occupancy (housing_need_milli, slice 6z), food/health/education from district service
    // coverage vs district residents, other four needs neutral
    // 500 until their systems exist. Employment opportunity
    // (district jobs vs 60% of district residents) maps to
    // [-500, 500] milliunits. Immigration is capped by the
    // district's own vacant capacity; an empty district with
    // homes attracts settlers at +250. Rates are placeholders
    // [GT], not benchmarks. District iteration is sorted by id
    // (union of cohort districts and built-state rows).
    std::vector<DistrictTotals> totals = district_totals(cohorts_);
    std::vector<int32_t> ids;
    for (const auto& t : totals) ids.push_back(t.district);
    for (size_t i = 0; i < districts_.size(); ++i)
      if (std::find(ids.begin(), ids.end(), districts_.district[i]) ==
          ids.end())
        ids.push_back(districts_.district[i]);
    std::sort(ids.begin(), ids.end());
    if (ids.empty()) ids.push_back(0);
    // ADR 0015 slice 3: commuter reading at month entry,
    // before migration moves anyone.
    const std::vector<CommuterFlow> commute =
        commuter_flows(cohorts_, districts_);
    for (int32_t d : ids) {
      int64_t residents = 0;
      int64_t employed_d = 0;
      for (const auto& t : totals)
        if (t.district == d) {
          residents = t.residents;
          employed_d = t.employed;
        }
      const size_t row = districts_.find(d);
      const int64_t d_homes = row < districts_.size()
                                  ? districts_.homes[row] : 0;
      const int64_t d_jobs = row < districts_.size()
                                 ? districts_.jobs[row] : 0;
      const DistrictServices d_services =
          row < districts_.size() ? districts_.services_of(row)
                                  : DistrictServices{};
      const int64_t d_capacity = d_homes * 3;
      const int64_t vacant =
          d_capacity > residents ? d_capacity - residents : 0;
      const int64_t housing_milli =
          housing_need_milli(residents, d_capacity);
      // Staffing reads employed as of month entry (last
      // month's assignment; ADR 0006 slice 1), never feeds
      // back into this month's employment step.
      // ADR 0010 slice 3: vacant homes without power/water
      // attract fewer migrants (housing need scaled by the
      // worse utility coverage; see utilities.hpp).
      const int64_t d_power = row < districts_.size()
                                  ? districts_.power_capacity[row]
                                  : 0;
      const int64_t d_water = row < districts_.size()
                                  ? districts_.water_capacity[row]
                                  : 0;
      auto clamp_u = [](int64_t v) {
        return v > kMaxUtilityUnits ? kMaxUtilityUnits : v;
      };
      const int64_t housing_serviced =
          housing_need_with_utilities(
              housing_milli,
              utility_gate(clamp_u(d_homes), clamp_u(d_jobs),
                           clamp_u(d_power),
                           clamp_u(d_water)));
      const DistrictNeeds needs = needs_from_services_staffed(
          housing_serviced, d_services, residents, employed_d,
          row < districts_.size() ? districts_.condition_of(row)
                                  : DistrictCondition{},
          austerity, d_homes, d_jobs,
          row < districts_.size() ? districts_.goods_stock[row]
                                  : -1);
      int64_t employment_milli = -500;
      if (residents > 0) {
        __int128 ratio = static_cast<__int128>(d_jobs) * 1000 /
                         (static_cast<__int128>(residents) * 3 / 5 + 1);
        __int128 delta = (ratio - 1000) / 2;
        employment_milli = delta < -500 ? -500
                           : (delta > 500 ? 500
                                          : static_cast<int64_t>(delta));
      }
      int64_t utility_milli =
          district_utility_milli_resident_weighted(needs, cohorts_,
                                                  d);
      if (utility_milli < 0) utility_milli = 500;  // fail neutral
      // Tax burden (ADR 0007 follow-up): disposable income
      // falls with the income-tax rate, so migration utility
      // drops by tax_per_mille / 2 milliunits [GT] (10% tax
      // = -50, 100% = -500). Settler bonus for an empty
      // district is exempt: nobody there pays tax yet.
      // Property levy burden likewise: rate/20 milliunits
      // (default 1/home = -50, 10/home = -500, 0 = none).
      // Slice 8e: above the old 10/home cap the burden
      // saturates (+1 per 160 milli, 750 at the new
      // 50/home cap) instead of forbidding the lever
      // outright [GT]; rates <= 10000 are unchanged, so
      // every prior exact/headless hash stands.
      const int64_t levy_burden_milli =
          property_tax_milli_per_home_ <= 10000
              ? property_tax_milli_per_home_ / 20
              : 500 + (property_tax_milli_per_home_ - 10000) / 160;
      const int64_t tax_burden_milli =
          income_tax_per_mille_ / 2 + levy_burden_milli;
      // ADR 0015 slice 3 + ADR 0016 slice 3: road
      // congestion after the transit split (plus crowding)
      // and long commutes lower the
      // district's pull; settler bonus exempt (no commuters
      // yet in an empty district).
      int64_t commute_penalty = 0;
      for (const CommuterFlow& f : commute)
        if (f.district == d)
          commute_penalty = district_commute_penalty_milli(
              f, d_services.transport_capacity, residents,
              row < districts_.size()
                  ? districts_.transit_capacity[row]
                  : 0);
      // ADR 0023 slice 4c: streets reaching the district
      // edge are the outside link, easing arrival.
      const int64_t edge_bonus = edge_connection_bonus_milli(
          roads_.touches_edge(d), roads_.road_count(d),
          roads_.largest_component_cells(d));
      const int64_t utility_delta =
          residents == 0 && d_homes > 0
              ? 250 + edge_bonus  // settlers, road-assisted
              : (utility_milli - 500) + employment_milli -
                    tax_burden_milli - commute_penalty +
                    edge_bonus;
      external_migration(&cohorts_, seed_, tick_, d, vacant,
                         utility_delta,
                         /*base_out_per_mille=*/20,
                         /*rho_per_mille=*/100);
      // Zoning development (ADR 0009 slice 2): demand is the
      // same readable utility that drives migration, mapped
      // to [0,1000] milli; an empty zoned district still has
      // founding demand 500 [GT] so first homes can appear.
      // Developed units enqueue construction rows (ADR 0008)
      // and land over build_months; the zoning fee is the
      // only treasury cost (development itself is private /
      // municipal auto-build [GT], revisit with playtest).
      // Civic units split equally across the seven services
      // (largest remainder, fixed order). Built+queued counts
      // against the ceiling, so development never overshoots.
      {
        const std::array<int64_t, kZoneUses> ceilings =
            zoning_.ceilings_of(d);
        // Only districts the player actually zoned take part:
        // development toward ceilings (slice 2) and gradual
        // abandonment of built excess above a lowered ceiling
        // (slice 3). Unzoned direct builds are untouched.
        if (zoning_.find(d) < zoning_.rows.size() &&
            row < districts_.size()) {
          const DistrictServices built_svc = d_services;
          const int64_t civic_built =
              built_svc.food_capacity +
              built_svc.health_capacity +
              built_svc.education_capacity +
              built_svc.leisure_capacity +
              built_svc.safety_capacity +
              built_svc.transport_capacity +
              built_svc.green_capacity;
          std::array<int64_t, kZoneUses> built = {
              d_homes, d_jobs, civic_built};
          std::array<int64_t, kZoneUses> queued = {0, 0, 0};
          for (const ConstructionRow& r : construction_.rows) {
            if (r.district != d) continue;
            const int64_t unbuilt =
                r.units_total - r.units_done;
            if (r.kind == 0) queued[0] += unbuilt;
            else if (r.kind == 1) queued[1] += unbuilt;
            else if (r.kind >= 2 && r.kind <= 8)
              queued[2] += unbuilt;
            // kinds 9/10 utilities: not zoned uses.
          }
          // Built/queued can exceed the zoning cap via direct
          // builds; clamp into the pure core's valid range
          // (gap is then zero, never negative development).
          for (int u = 0; u < kZoneUses; ++u) {
            if (built[u] > kMaxZonedUnits)
              built[u] = kMaxZonedUnits;
            if (queued[u] > kMaxZonedUnits)
              queued[u] = kMaxZonedUnits;
          }
          // Demand maps the migration utility delta (range
          // about [-1000,750]) onto [0,1000] with a floor
          // from the zoning itself: a zoned district with
          // no homes yet reads low utility precisely
          // because nothing is built, so raw utility would
          // stall first development forever [GT].
          int64_t demand = 600 + utility_delta / 2;
          if (residents == 0 && demand < 500) demand = 500;
          if (demand < 0) demand = 0;
          if (demand > 1000) demand = 1000;
          // Utilities gate (ADR 0010 slice 2): development
          // demand scales by worse power/water coverage
          // (floor 100 milli, never hard-stalls).
          int64_t gate_factor_milli = 1000;
          {
            auto clamp_u = [](int64_t v) {
              return v > kMaxUtilityUnits ? kMaxUtilityUnits : v;
            };
            const UtilityGate gate = utility_gate(
                clamp_u(districts_.homes[row]),
                clamp_u(districts_.jobs[row]),
                clamp_u(districts_.power_capacity[row]),
                clamp_u(districts_.water_capacity[row]));
            if (gate.applied) {
              gate_factor_milli = gate.factor_milli;
              demand = demand * gate.factor_milli / 1000;
            }
          }
          // Land value (ADR 0012 slice 2): desirable
          // districts develop faster, blighted slower, from
          // the same derived reading DistrictSummary shows.
          {
            const int64_t util_clamped =
                utility_milli > 1000 ? 1000 : utility_milli;
            const LandValueReading lv = land_value_reading(
                util_clamped, needs.environment,
                employment_access_district_milli(
                    districts_,
                    GridCell{districts_.grid_x[row],
                             districts_.grid_y[row]},
                    cohort_eligible_workers(cohorts_, d)),
                gate_factor_milli,
                district_centrality_milli(
                    cohorts_, districts_,
                    GridCell{districts_.grid_x[row],
                             districts_.grid_y[row]}));
            if (lv.applied) {
              demand = demand *
                       land_value_demand_factor_milli(
                           lv.value_milli) /
                       1000;
              if (demand > 1000) demand = 1000;
              if (demand < 0) demand = 0;
            }
          }
          // Road access (ADR 0023 slice 4b): streets make
          // zoned land develop faster; no-road districts
          // still develop at 700 milli, connected network
          // up to 1150 [GT].
          {
            const int64_t cells = roads_.road_count(d);
            const int64_t largest =
                roads_.largest_component_cells(d);
            demand = demand *
                     road_access_factor_milli(cells, largest) /
                     1000;
            if (demand > 1000) demand = 1000;
            if (demand < 0) demand = 0;
          }
          // Abandonment first (slice 3): remove this month's
          // share of built excess, salvage into treasury.
          // Civic removal splits proportional to each
          // service's capacity (largest remainder, exact
          // total); residents are never evicted directly --
          // shrinking homes feed migration next month.
          const ZoningAbandonMonth ab =
              zoning_abandon_month(ceilings, built);
          if (ab.applied) {
            int64_t refund = 0;
            int64_t civic_remove[7] = {};
            if (ab.abandoned[0] > 0) {
              districts_.homes[row] -= ab.abandoned[0];
              refund += salvage_refund(0, ab.abandoned[0]);
              built[0] -= ab.abandoned[0];
            }
            if (ab.abandoned[1] > 0) {
              districts_.jobs[row] -= ab.abandoned[1];
              refund += salvage_refund(1, ab.abandoned[1]);
              built[1] -= ab.abandoned[1];
            }
            if (ab.abandoned[2] > 0 && civic_built > 0) {
              int64_t* caps[7] = {
                  &districts_.food_capacity[row],
                  &districts_.health_capacity[row],
                  &districts_.education_capacity[row],
                  &districts_.leisure_capacity[row],
                  &districts_.safety_capacity[row],
                  &districts_.transport_capacity[row],
                  &districts_.green_capacity[row]};
              int64_t remove[7] = {};
              int64_t assigned = 0;
              for (int svc = 0; svc < 7; ++svc) {
                remove[svc] = static_cast<int64_t>(
                    static_cast<__int128>(ab.abandoned[2]) *
                    *caps[svc] / civic_built);
                assigned += remove[svc];
              }
              for (int svc = 0;
                   assigned < ab.abandoned[2] && svc < 7;
                   ++svc)
                if (remove[svc] < *caps[svc]) {
                  ++remove[svc];
                  ++assigned;
                }
              for (int svc = 0; svc < 7; ++svc)
                if (remove[svc] > 0) {
                  *caps[svc] -= remove[svc];
                  refund += salvage_refund(2 + svc,
                                            remove[svc]);
                }
              built[2] -= ab.abandoned[2];
            }
            if (ab.abandoned[2] > 0 && civic_built > 0) {
              // Recompute the split for rect freeing below
              // (same proportional rule as capacity removal).
              int64_t assigned = 0;
              const int64_t caps0[7] = {
                  built_svc.food_capacity,
                  built_svc.health_capacity,
                  built_svc.education_capacity,
                  built_svc.leisure_capacity,
                  built_svc.safety_capacity,
                  built_svc.transport_capacity,
                  built_svc.green_capacity};
              for (int svc = 0; svc < 7; ++svc) {
                civic_remove[svc] = static_cast<int64_t>(
                    static_cast<__int128>(ab.abandoned[2]) *
                    caps0[svc] / civic_built);
                assigned += civic_remove[svc];
              }
              for (int svc = 0;
                   assigned < ab.abandoned[2] && svc < 7;
                   ++svc)
                if (civic_remove[svc] < caps0[svc]) {
                  ++civic_remove[svc];
                  ++assigned;
                }
            }
            const int64_t units = ab.abandoned[0] +
                                  ab.abandoned[1] +
                                  ab.abandoned[2];
            if (units > 0) {
              __int128 bal =
                  static_cast<__int128>(treasury_) + refund;
              treasury_ = bal > kMaxBalance
                              ? kMaxBalance
                              : static_cast<int64_t>(bal);
              last_abandonment_.units += units;
              last_abandonment_.refund += refund;
            }
            // Slice 4c: free the newest auto-built rects
            // matching this month's abandoned units (civic
            // by exact service kind). Player entries are
            // never selected; unplaced abandonment simply
            // has no rect to free.
            {
              std::vector<PlacedBuilding> freeing;
              auto collect = [&](std::vector<size_t> idx) {
                for (size_t i : idx)
                  freeing.push_back(registry_[i]);
              };
              collect(select_abandonment(registry_, d, 0,
                                         ab.abandoned[0]));
              collect(select_abandonment(registry_, d, 1,
                                         ab.abandoned[1]));
              for (int svc = 0; svc < 7; ++svc)
                collect(select_abandonment_kind(
                    registry_, d, 2 + svc,
                    civic_remove[svc]));
              for (const PlacedBuilding& b : freeing) {
                const auto fp = footprint_for_kind(
                    static_cast<int>(b.kind));
                if (!fp ||
                    !placement_.clear_rect(
                        b.district, b.cell_x, b.cell_z,
                        fp->width, fp->depth))
                  continue;
                registry_.erase(
                    std::remove_if(
                        registry_.begin(), registry_.end(),
                        [&](const PlacedBuilding& e) {
                          return e.district == b.district &&
                                 e.cell_x == b.cell_x &&
                                 e.cell_z == b.cell_z;
                        }),
                    registry_.end());
              }
            }
          }
          const ZoningMonth dev = zoning_develop_month(
              ceilings, built, queued, demand);
          if (dev.applied) {
            // ADR 0022 slice 2: development claims real
            // cells (cap kZoningCellClaimsPerMonth per
            // district/month [GT], one unit per claimed
            // cell, round-robin across kinds so homes
            // cannot starve jobs/civic); units beyond the
            // cap, or with no free anchor, stay district-
            // wide exactly as before. Total developed
            // units are conserved: placed + unplaced ==
            // dev.developed per kind. No save change:
            // snapshot v17 persists queue cells + grid.
            int64_t units_by_kind[9] = {};
            units_by_kind[0] = dev.developed[0];
            units_by_kind[1] = dev.developed[1];
            if (dev.developed[2] > 0) {
              const int64_t each = dev.developed[2] / 7;
              const int64_t rem = dev.developed[2] % 7;
              for (int svc = 0; svc < 7; ++svc)
                units_by_kind[2 + svc] =
                    each + (svc < rem ? 1 : 0);
            }
            int64_t placed_by_kind[9] = {};
            bool kind_blocked[9] = {};
            int64_t claims_left = kZoningCellClaimsPerMonth;
            const bool grid_ok = ensure_placement(d);
            const uint64_t claim_seed =
                seed_ ^ (tick_ * 0x9e3779b97f4a7c15ull) ^
                (static_cast<uint64_t>(d) *
                 0x100000001b3ull);
            while (grid_ok && claims_left > 0) {
              bool progressed = false;
              for (int kind = 0; kind < 9 && claims_left > 0;
                   ++kind) {
                if (kind_blocked[kind] ||
                    placed_by_kind[kind] >=
                        units_by_kind[kind])
                  continue;
                const auto fp = footprint_for_kind(kind);
                const auto anchor =
                    fp ? find_frontage_anchor(
                             placement_, roads_, d,
                             fp->width, fp->depth,
                             claim_seed)
                       : std::nullopt;
                if (!anchor ||
                    !placement_.reserve_rect(
                        d, anchor->local_x, anchor->local_z,
                        fp->width, fp->depth)) {
                  kind_blocked[kind] = true;  // grid full
                  continue;
                }
                if (construction_.enqueue(
                        d, kind, 1, anchor->local_x,
                        anchor->local_z,
                        /*auto_built=*/true) == 0) {
                  placement_.release_rect(
                      d, anchor->local_x, anchor->local_z,
                      fp->width, fp->depth);
                  kind_blocked[kind] = true;
                  continue;
                }
                ++placed_by_kind[kind];
                --claims_left;
                progressed = true;
              }
              if (!progressed) break;
            }
            for (int kind = 0; kind < 9; ++kind) {
              const int64_t rest_units =
                  units_by_kind[kind] - placed_by_kind[kind];
              if (rest_units > 0)
                construction_.enqueue(d, kind, rest_units);
            }
          }
        }
      }
    }
    // Employment follows workplaces (age-band participation,
    // ADR 0005 slice 2), commuting-aware per district:
    // local hires first, surplus jobs hire commuters. Exact
    // conservation, deterministic. No jobs => employed 0.
    if (population() > 0) {
      assign_employment_districts(&cohorts_, districts_);
      // Wage income follows employment (placeholder 1500
      // units/worker/month until sector wages land, plan 11.4).
      assign_income(&cohorts_, int64_t{1500} << core::Fixed::kFracBits);
    }
    // Goods (ADR 0017 slices 2+4): production at the
    // workplace district (local hires + commuters in),
    // consumption by residents at home, then surplus above
    // a one-month reserve ships nearest-first to districts
    // below one month's demand (exact conservation). Runs
    // after employment so filled jobs are this month's.
    {
      const auto flows = commuter_flows(cohorts_, districts_);
      const auto totals = district_totals(cohorts_);
      std::vector<GoodsTradeNode> nodes;
      nodes.reserve(districts_.size());
      for (size_t i = 0; i < districts_.size(); ++i) {
        const int32_t d = districts_.district[i];
        int64_t residents = 0, commuters_in = 0;
        for (const auto& t : totals)
          if (t.district == d) residents = t.residents;
        for (const auto& f : flows)
          if (f.district == d) commuters_in = f.commuters_in;
        const int64_t eligible =
            cohort_eligible_workers(cohorts_, d);
        const int64_t local_hires =
            districts_.jobs[i] < eligible ? districts_.jobs[i]
                                          : eligible;
        districts_.goods_stock[i] =
            goods_month(districts_.goods_stock[i],
                        goods_produced_milli(local_hires +
                                             commuters_in),
                        goods_demand_milli(residents))
                .stock_after;
        nodes.push_back({d, districts_.goods_stock[i], residents,
                         districts_.grid_x[i],
                         districts_.grid_y[i]});
      }
      const GoodsTradeResult trade = goods_trade_month(nodes);
      if (trade.applied &&
          trade.stock_after.size() == districts_.size())
        districts_.goods_stock = trade.stock_after;
    }
    // City budget (ADR 0007 slice 2): tax on this month's wage
    // income minus upkeep of built capacity, after income
    // assignment. Runs even with no residents (upkeep is due
    // on what is built); deficit is kept, never hidden.
    // ADR 0012 slice 3: levy reads the same derived land
    // values the summary/HUD shows, aligned to district
    // rows; districts absent from summaries price neutral.
    std::vector<int64_t> land_values(districts_.size(), 1000);
    for (const DistrictSummary& s : district_summaries(
             cohorts_, districts_,
             deficit_austerity_milli(treasury_),
             &construction_)) {
      const size_t row = districts_.find(s.district);
      if (row < districts_.size())
        land_values[row] = s.land_value_milli;
    }
    // ADR 0016 slice 4: fare revenue from this month's
    // transit riders (home-district mode split, same
    // reading as summary/utility).
    int64_t transit_riders = 0;
    for (const CommuterFlow& f :
         commuter_flows(cohorts_, districts_)) {
      const size_t row = districts_.find(f.district);
      if (row < districts_.size())
        transit_riders += split_commuters(
            f.commuters_out, districts_.transit_capacity[row])
            .transit_riders;
    }
    const BudgetMonth month = monthly_budget(
        treasury_, total_income_raw(), districts_,
        BudgetPolicy{income_tax_per_mille_,
                     property_tax_milli_per_home_},
        &land_values, transit_riders, population());
    if (month.applied) {
      treasury_ = month.balance_after;
      last_budget_ = month;
    }
    // Objective grant (ADR 0020 slice 5b): after the budget
    // step, pay each newly completed objective above the
    // persisted paid mark exactly once (anti-farm: the mark
    // never retreats, regression/re-meet pays nothing).
    // Utility is the resident-weighted district summary
    // reading, same as the shell objective line.
    {
      __int128 weighted = 0;
      int64_t residents = 0;
      for (const DistrictSummary& s : district_summaries(
               cohorts_, districts_,
               deficit_austerity_milli(treasury_),
               &construction_)) {
        weighted += static_cast<__int128>(s.utility_milli) *
                    s.residents;
        residents += s.residents;
      }
      const int64_t utility =
          residents > 0
              ? static_cast<int64_t>(weighted / residents)
              : 0;
      const ObjectiveGrantDue due = objective_grant_due(
          objectives_paid_,
          evaluate_objectives(population(), treasury_, utility)
              .completed);
      objectives_paid_ = due.new_paid;
      last_objective_grant_ = due.amount;
      if (due.amount > 0) {
        const __int128 bal =
            static_cast<__int128>(treasury_) + due.amount;
        treasury_ = bal > kMaxBalance
                        ? kMaxBalance
                        : static_cast<int64_t>(bal);
      }
    }
  }
}

uint64_t Sim::state_hash() const {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, seed_);
  h = core::hash_mix(h, tick_);
  h = core::hash_mix(h, districts_.state_hash());
  h = core::hash_mix(h, cohorts_.state_hash());
  h = core::hash_mix(h, static_cast<uint64_t>(treasury_));
  h = core::hash_mix(h, static_cast<uint64_t>(income_tax_per_mille_));
  h = core::hash_mix(
      h, static_cast<uint64_t>(property_tax_milli_per_home_));
  h = core::hash_mix(h, construction_.state_hash());
  h = core::hash_mix(h, zoning_.state_hash());
  // ADR 0021 slice 2b-ii: placement grid (snapshot v17).
  h = core::hash_mix(h, placement_.hash());
  h = core::hash_mix(
      h, static_cast<uint64_t>(placement_.district_count()));
  // ADR 0022 slice 4b-ii: placed-building registry.
  h = core::hash_mix(
      h, placed_registry_hash_canonical(registry_));
  // ADR 0023 slice 2b: road cells (snapshot v19).
  h = core::hash_mix(h, roads_.hash());
  h = core::hash_mix(
      h, static_cast<uint64_t>(roads_.district_count()));
  // ADR 0020 slice 5b: objectives-paid mark (snapshot v20).
  h = core::hash_mix(
      h, static_cast<uint64_t>(objectives_paid_));
  return h;
}

}  // namespace astivale::sim
