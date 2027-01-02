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
  // Move all staged commands into the sim, stamped with
  // next_tick. Returns how many were enqueued.
  size_t drain_into(Sim& sim, uint64_t next_tick) {
    std::vector<Command> staged;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      staged.swap(pending_);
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
    const size_t dropped = pending_.size();
    pending_.clear();
    return dropped;
  }
  size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pending_.size();
  }

 private:
  mutable std::mutex mutex_;
  std::vector<Command> pending_;
};

}  // namespace astivale::sim
