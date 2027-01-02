#pragma once
// ADR 0018 slice 1: player-tool -> sim Command mapping.
// The shell (touch UI later) speaks in tools; the sim speaks
// in Commands. This pure layer is the only translation, so
// UI code can never enqueue a malformed command: unknown
// tool, negative district, zero/oversized build, or an
// out-of-range policy value fails closed (no command).
// Amounts are validated, never silently clamped, so the UI
// shows the player exactly what was rejected. Demolition is
// its own tool with a positive amount (sign applied here).
#include <cstdint>
#include <mutex>
#include <optional>
#include "astivale/sim/sim.hpp"

namespace astivale::sim {

enum class PlayerTool : uint32_t {
  kBuildHomes = 1,
  kBuildJobs = 2,
  kBuildFood = 3,
  kBuildHealth = 4,
  kBuildEducation = 5,
  kBuildLeisure = 6,
  kBuildSafety = 7,
  kBuildTransport = 8,
  kBuildGreen = 9,
  kBuildPower = 10,
  kBuildWater = 11,
  kBuildTransit = 12,
  kDemolishHomes = 13,
  kDemolishJobs = 14,
  kZoneResidential = 15,
  kZoneCommercial = 16,
  kZoneCivic = 17,
  kSetIncomeTax = 18,     // amount: per mille [0, 1000]
  kSetPropertyTax = 19,   // amount: milli/home [0, 10000]
  kMaintainServices = 20, // amount: money budget > 0, all 7
  kPaveRoad = 21,        // drag segment, make_road_command
  kDemolishRoad = 22,    // single cell, make_road_command
  kFoundDistrict = 23,   // ADR 0026: district = expected
                         // new id, amount must be 0
  kSeedDistrict = 24,    // ADR 0026 slice 6b: amount 0;
                         // queue expands the seed bundle
                         // against live sim state at drain
};

// One tap may queue at most this many units [GT]; larger
// builds are repeated taps, keeping a stray input from
// committing the whole treasury in one command.
inline constexpr int64_t kMaxToolUnits = 100000;
inline constexpr int64_t kMaxMaintainBudget = 100000000;

inline std::optional<Command> make_player_command(
    PlayerTool tool, int32_t district, int64_t amount,
    uint64_t tick, int32_t cell_x = -1, int32_t cell_z = -1) {
  if (district < 0) return std::nullopt;
  // ADR 0021 slice 3a + demolish-at-cell: a tapped cell
  // rides only on build/demolish tools; every other tool
  // with a cell fails closed.
  const bool unplaced = cell_x == -1 && cell_z == -1;
  const bool placed = cell_x >= 0 && cell_x < 64 &&
                      cell_z >= 0 && cell_z < 64;
  if (!unplaced && !placed) return std::nullopt;
  const bool build_tool =
      static_cast<uint32_t>(tool) >= 1 &&
      static_cast<uint32_t>(tool) <= 14;
  if (placed && !build_tool) return std::nullopt;
  auto build = [&](CommandType type) -> std::optional<Command> {
    if (amount <= 0 || amount > kMaxToolUnits)
      return std::nullopt;
    return Command{tick, type, amount, district, cell_x,
                   cell_z};
  };
  switch (tool) {
    case PlayerTool::kBuildHomes:
      return build(CommandType::kBuildHomes);
    case PlayerTool::kBuildJobs:
      return build(CommandType::kAddJobs);
    case PlayerTool::kBuildFood:
      return build(CommandType::kAddFoodCapacity);
    case PlayerTool::kBuildHealth:
      return build(CommandType::kAddHealthCapacity);
    case PlayerTool::kBuildEducation:
      return build(CommandType::kAddEducationCapacity);
    case PlayerTool::kBuildLeisure:
      return build(CommandType::kAddLeisureCapacity);
    case PlayerTool::kBuildSafety:
      return build(CommandType::kAddSafetyCapacity);
    case PlayerTool::kBuildTransport:
      return build(CommandType::kAddTransportCapacity);
    case PlayerTool::kBuildGreen:
      return build(CommandType::kAddGreenCapacity);
    case PlayerTool::kBuildPower:
      return build(CommandType::kAddPowerCapacity);
    case PlayerTool::kBuildWater:
      return build(CommandType::kAddWaterCapacity);
    case PlayerTool::kBuildTransit:
      return build(CommandType::kAddTransitCapacity);
    case PlayerTool::kDemolishHomes: {
      auto c = build(CommandType::kBuildHomes);
      if (c) c->amount = -c->amount;
      return c;
    }
    case PlayerTool::kDemolishJobs: {
      auto c = build(CommandType::kAddJobs);
      if (c) c->amount = -c->amount;
      return c;
    }
    case PlayerTool::kZoneResidential:
    case PlayerTool::kZoneCommercial:
    case PlayerTool::kZoneCivic: {
      if (amount < 0 || amount > kMaxZonedUnits)
        return std::nullopt;
      const CommandType type =
          tool == PlayerTool::kZoneResidential
              ? CommandType::kZoneResidential
              : tool == PlayerTool::kZoneCommercial
                    ? CommandType::kZoneCommercial
                    : CommandType::kZoneCivic;
      return Command{tick, type, amount, district};
    }
    case PlayerTool::kSetIncomeTax:
      if (amount < 0 || amount > 1000) return std::nullopt;
      return Command{tick, CommandType::kSetIncomeTaxPerMille,
                     amount, district};
    case PlayerTool::kSetPropertyTax:
      if (amount < 0 || amount > 10000) return std::nullopt;
      return Command{tick,
                     CommandType::kSetPropertyTaxMilliPerHome,
                     amount, district};
    case PlayerTool::kFoundDistrict:
      if (amount != 0) return std::nullopt;
      return Command{tick, CommandType::kFoundDistrict, 0,
                     district};
    case PlayerTool::kMaintainServices:
      // One command per service is the caller's loop; this
      // mapping returns the first (food) and the caller uses
      // maintain_service_commands() for the full set.
      if (amount <= 0 || amount > kMaxMaintainBudget)
        return std::nullopt;
      return Command{tick, CommandType::kMaintainFood, amount,
                     district};
  }
  return std::nullopt;  // unknown tool value
}

// ADR 0023 slice 3b core: road drag -> command. Pave
// takes both endpoints (each 0..63); demolish takes one
// cell (endpoints must match). Any other tool or hostile
// coordinate fails closed; amount packing is the sim's.
inline std::optional<Command> make_road_command(
    PlayerTool tool, int32_t district, int32_t x0, int32_t z0,
    int32_t x1, int32_t z1, uint64_t tick) {
  if (district < 0) return std::nullopt;
  auto in = [](int32_t v) { return v >= 0 && v < 64; };
  if (!in(x0) || !in(z0) || !in(x1) || !in(z1))
    return std::nullopt;
  if (tool == PlayerTool::kPaveRoad)
    return Command{tick, CommandType::kPaveRoad,
                   pack_road_segment(x0, z0, x1, z1), district};
  if (tool == PlayerTool::kDemolishRoad) {
    if (x0 != x1 || z0 != z1) return std::nullopt;
    return Command{tick, CommandType::kDemolishRoad,
                   x0 + 64 * z0, district};
  }
  return std::nullopt;
}

// ADR 0026 slice 6b: seed bundle -> build commands, one
// per nonzero piece, district-wide (no placement cell).
// Hostile bundle fields (negative / oversized) are skipped
// piece by piece; a negative district yields no commands.
inline std::vector<Command> seed_bundle_commands(
    const SeedBundle& bundle, int32_t district,
    uint64_t tick) {
  std::vector<Command> out;
  if (district < 0) return out;
  const struct {
    int64_t amount;
    CommandType type;
  } pieces[] = {
      {bundle.homes, CommandType::kBuildHomes},
      {bundle.jobs, CommandType::kAddJobs},
      {bundle.food, CommandType::kAddFoodCapacity},
      {bundle.health, CommandType::kAddHealthCapacity},
      {bundle.education, CommandType::kAddEducationCapacity},
      {bundle.leisure, CommandType::kAddLeisureCapacity},
      {bundle.safety, CommandType::kAddSafetyCapacity},
      {bundle.transport, CommandType::kAddTransportCapacity},
      {bundle.green, CommandType::kAddGreenCapacity},
      {bundle.power, CommandType::kAddPowerCapacity},
      {bundle.water, CommandType::kAddWaterCapacity},
  };
  for (const auto& piece : pieces) {
    if (piece.amount <= 0 || piece.amount > kMaxToolUnits)
      continue;
    out.push_back(
        Command{tick, piece.type, piece.amount, district});
  }
  return out;
}

// Full maintenance set: budget split evenly across the 7
// services, remainder to the earliest services, exact sum.
// Empty when invalid.
inline std::vector<Command> maintain_service_commands(
    int32_t district, int64_t budget, uint64_t tick) {
  std::vector<Command> out;
  if (district < 0 || budget <= 0 ||
      budget > kMaxMaintainBudget)
    return out;
  const CommandType types[7] = {
      CommandType::kMaintainFood, CommandType::kMaintainHealth,
      CommandType::kMaintainEducation,
      CommandType::kMaintainLeisure, CommandType::kMaintainSafety,
      CommandType::kMaintainTransport,
      CommandType::kMaintainGreen};
  const int64_t each = budget / 7;
  const int64_t rem = budget % 7;
  for (int i = 0; i < 7; ++i) {
    const int64_t amount = each + (i < rem ? 1 : 0);
    if (amount > 0)
      out.push_back(Command{tick, types[i], amount, district});
  }
  return out;
}

// ADR 0018 slice 2 (core): thread-safe staging queue
// between the UI/JNI thread and the sim thread. Tools are
// validated on push (rejected tools never enter); tick is
// assigned at drain time to the sim's next tick so a tap
// during a long frame still lands deterministically in
// command-log order. Bounded: a full queue rejects instead
// of growing without limit under a stuck sim thread.
class PlayerCommandQueue {
 public:
  static constexpr size_t kCapacity = 256;
  bool push_tool(PlayerTool tool, int32_t district,
                 int64_t amount, int32_t cell_x = -1,
                 int32_t cell_z = -1) {
    if (tool == PlayerTool::kSeedDistrict) {
      // Slice 6b: stage a marker only; the bundle depends
      // on live district state, so it expands in
      // drain_into. A second pending seed for the same
      // district is rejected (no double-order).
      if (district < 0 || amount != 0 || cell_x != -1 ||
          cell_z != -1)
        return false;
      std::lock_guard<std::mutex> lock(mutex_);
      if (pending_.size() + pending_seeds_.size() >=
          kCapacity)
        return false;
      for (int32_t pending : pending_seeds_)
        if (pending == district) return false;
      pending_seeds_.push_back(district);
      return true;
    }
    if (tool == PlayerTool::kMaintainServices) {
      // Maintenance is district-wide; a cell fails closed.
      if (cell_x != -1 || cell_z != -1) return false;
      auto cmds = maintain_service_commands(district, amount, 0);
      if (cmds.empty()) return false;
      std::lock_guard<std::mutex> lock(mutex_);
      if (pending_.size() + cmds.size() > kCapacity)
        return false;
      for (const Command& c : cmds) pending_.push_back(c);
      return true;
    }
    auto cmd = make_player_command(tool, district, amount, 0,
                                   cell_x, cell_z);
    if (!cmd) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (pending_.size() >= kCapacity) return false;
    pending_.push_back(*cmd);
    return true;
  }
  bool push_road(PlayerTool tool, int32_t district,
                 int32_t x0, int32_t z0, int32_t x1,
                 int32_t z1) {
    auto cmd = make_road_command(tool, district, x0, z0, x1,
                                 z1, 0);
    if (!cmd) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (pending_.size() >= kCapacity) return false;
    pending_.push_back(*cmd);
    return true;
  }
  // Outcome of the most recent seed expansion (slice 6b),
  // for shell log/HUD evidence; take_* consumes it.
  struct SeedOutcome {
    int32_t district = -1;
    size_t pieces = 0;
  };
  std::optional<SeedOutcome> take_seed_outcome() {
    std::lock_guard<std::mutex> lock(mutex_);
    auto out = seed_outcome_;
    seed_outcome_.reset();
    return out;
  }

  // Move all staged commands into the sim, stamped with
  // next_tick. Seed markers expand against the sim's live
  // district summaries first (only missing pieces, never
  // double-ordered; inhabited/unknown district expands to
  // zero pieces). Returns how many commands were enqueued.
  size_t drain_into(Sim& sim, uint64_t next_tick) {
    std::vector<Command> staged;
    std::vector<int32_t> seeds;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      staged.swap(pending_);
      seeds.swap(pending_seeds_);
    }
    for (int32_t district : seeds) {
      SeedBundle bundle;
      for (const auto& d : district_summaries(
               sim.cohorts(), sim.districts(),
               deficit_austerity_milli(sim.treasury()),
               &sim.construction_queue())) {
        if (d.district != district) continue;
        int64_t queued_kind[12] = {};
        for (const auto& row :
             sim.construction_queue().rows) {
          if (row.district != district || row.kind < 0 ||
              row.kind > 11)
            continue;
          const int64_t left =
              row.units_total - row.units_done;
          if (left > 0) queued_kind[row.kind] += left;
        }
        const int64_t service_capacity =
            d.services.food_capacity +
            d.services.health_capacity +
            d.services.education_capacity +
            d.services.leisure_capacity +
            d.services.safety_capacity +
            d.services.transport_capacity +
            d.services.green_capacity;
        bundle = district_seed_bundle(
            d.residents, d.homes, d.jobs, service_capacity,
            queued_kind[0], queued_kind[1],
            queued_kind[2] + queued_kind[3] +
                queued_kind[4] + queued_kind[5] +
                queued_kind[6] + queued_kind[7] +
                queued_kind[8]);
        if (d.residents <= kSeedMaxResidents) {
          // Refine per piece: the bundle's service gate is
          // aggregate, so a district with food built but
          // no power would otherwise skip power/water.
          auto piece = [](int64_t built, int64_t queued,
                          int64_t want) {
            return built <= 0 && queued <= 0 ? want : 0;
          };
          bundle.homes = piece(d.homes, queued_kind[0], 500);
          bundle.jobs = piece(d.jobs, queued_kind[1], 300);
          bundle.food = piece(d.services.food_capacity,
                              queued_kind[2], 500);
          bundle.health = piece(d.services.health_capacity,
                                queued_kind[3], 500);
          bundle.education =
              piece(d.services.education_capacity,
                    queued_kind[4], 500);
          bundle.leisure = piece(
              d.services.leisure_capacity, queued_kind[5], 500);
          bundle.safety = piece(
              d.services.safety_capacity, queued_kind[6], 500);
          bundle.transport = piece(
              d.services.transport_capacity, queued_kind[7],
              500);
          bundle.green = piece(d.services.green_capacity,
                               queued_kind[8], 500);
          bundle.power =
              piece(d.power_capacity, queued_kind[9], 500);
          bundle.water =
              piece(d.water_capacity, queued_kind[10], 500);
        }
        break;
      }
      auto cmds =
          seed_bundle_commands(bundle, district, next_tick);
      {
        std::lock_guard<std::mutex> lock(mutex_);
        seed_outcome_ = SeedOutcome{district, cmds.size()};
      }
      for (const Command& c : cmds) staged.push_back(c);
    }
    for (Command& c : staged) {
      c.tick = next_tick;
      sim.enqueue(c);
    }
    return staged.size();
  }
  // ADR 0024 slice 3: drop staged commands (new-city reset
  // must not replay the old city's tools into the new one).
  // Returns how many were dropped.
  size_t clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t dropped =
        pending_.size() + pending_seeds_.size();
    pending_.clear();
    pending_seeds_.clear();
    seed_outcome_.reset();
    return dropped;
  }
  size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pending_.size() + pending_seeds_.size();
  }

 private:
  mutable std::mutex mutex_;
  std::vector<Command> pending_;
  std::vector<int32_t> pending_seeds_;
  std::optional<SeedOutcome> seed_outcome_;
};

}  // namespace astivale::sim
