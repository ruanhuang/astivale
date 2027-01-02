#pragma once
// ADR 0018 slice 3 (core): tool-palette state machine for
// the touch UI. Pure and host-testable: the shell renders
// labels and forwards taps, this layer owns selection
// (tool, district, amount step) and stages validated tools
// into the PlayerCommandQueue. Selection can never produce
// an invalid tool call: district is clamped to the known
// district count, amounts come from a fixed step table,
// and apply() reports the queue's accept/reject verbatim
// for UI feedback. Labels are Vietnamese + English first
// class (master plan); no other game's names or UI text.
#include <cstddef>
#include <cstdint>
#include <string_view>
#include "astivale/sim/expansion.hpp"
#include "astivale/sim/player_tools.hpp"

namespace astivale::sim {

struct PaletteEntry {
  PlayerTool tool;
  std::string_view label_en;
  std::string_view label_vi;
  int64_t default_amount;
};

// Build/demolish/zone/maintain tools offered on the palette.
// Tax policy tools stay off the palette (policy panel
// later); every entry's default amount must validate.
inline constexpr PaletteEntry kPaletteEntries[] = {
    {PlayerTool::kBuildHomes, "Homes", "Nhà ở", 100},
    {PlayerTool::kBuildJobs, "Jobs", "Việc làm", 50},
    {PlayerTool::kBuildFood, "Food", "Thực phẩm", 100},
    {PlayerTool::kBuildHealth, "Health", "Y tế", 50},
    {PlayerTool::kBuildEducation, "Education", "Giáo dục", 50},
    {PlayerTool::kBuildLeisure, "Leisure", "Giải trí", 50},
    {PlayerTool::kBuildSafety, "Safety", "An toàn", 50},
    {PlayerTool::kBuildTransport, "Transport", "Giao thông", 50},
    {PlayerTool::kBuildGreen, "Green", "Cây xanh", 50},
    {PlayerTool::kBuildPower, "Power", "Điện", 100},
    {PlayerTool::kBuildWater, "Water", "Nước", 100},
    {PlayerTool::kBuildTransit, "Transit", "Xe buýt", 50},
    {PlayerTool::kDemolishHomes, "Demolish homes",
     "Phá nhà ở", 10},
    {PlayerTool::kDemolishJobs, "Demolish jobs",
     "Phá việc làm", 10},
    {PlayerTool::kZoneResidential, "Zone homes",
     "Quy hoạch nhà ở", 1000},
    {PlayerTool::kZoneCommercial, "Zone jobs",
     "Quy hoạch việc làm", 500},
    {PlayerTool::kZoneCivic, "Zone civic",
     "Quy hoạch công ích", 2000},
    {PlayerTool::kMaintainServices, "Maintain services",
     "Bảo trì dịch vụ", 700},
    // ADR 0026 slice 3a: amount step ignored; apply()
    // gates on the live expansion quote (pop + treasury).
    {PlayerTool::kFoundDistrict, "New district",
     "Quận mới", 0},
    // ADR 0026 slice 6b: amount step ignored; the queue
    // expands only the missing seed pieces at drain.
    {PlayerTool::kSeedDistrict, "Seed district",
     "Gieo quận", 0},
};
inline constexpr size_t kPaletteEntryCount =
    sizeof(kPaletteEntries) / sizeof(kPaletteEntries[0]);

// Amount steps the player cycles through; zone ceilings and
// maintenance budgets scale the same steps x10 at apply
// time via the entry default ratio (see amount()).
inline constexpr int64_t kPaletteAmountSteps[] = {10, 50, 100,
                                                  500, 1000};
inline constexpr size_t kPaletteStepCount =
    sizeof(kPaletteAmountSteps) /
    sizeof(kPaletteAmountSteps[0]);

class ToolPalette {
 public:
  // district_count: districts the player may target (>= 1;
  // hostile values clamp to 1 so district 0 always exists).
  explicit ToolPalette(int32_t district_count)
      : district_count_(district_count < 1 ? 1
                                           : district_count) {}

  size_t selected_index() const { return index_; }
  const PaletteEntry& selected() const {
    return kPaletteEntries[index_];
  }
  int32_t district() const { return district_; }
  int32_t district_count() const { return district_count_; }
  size_t amount_step() const { return step_; }

  // Amount that apply() will stage: the step value scaled
  // so the middle step (100) equals the entry default.
  int64_t amount() const {
    const int64_t scaled =
        selected().default_amount *
        kPaletteAmountSteps[step_] / 100;
    return scaled < 1 ? 1 : scaled;
  }

  void select(size_t index) {
    if (index < kPaletteEntryCount) index_ = index;
  }
  void cycle_tool(int32_t delta) {
    const int64_t n = static_cast<int64_t>(kPaletteEntryCount);
    int64_t next =
        (static_cast<int64_t>(index_) + delta) % n;
    if (next < 0) next += n;
    index_ = static_cast<size_t>(next);
  }
  void cycle_district(int32_t delta) {
    int64_t next =
        (static_cast<int64_t>(district_) + delta) %
        district_count_;
    if (next < 0) next += district_count_;
    district_ = static_cast<int32_t>(next);
  }
  // District count can grow as the city expands; selection
  // stays valid (clamped into the new range).
  void set_district_count(int32_t count) {
    district_count_ = count < 1 ? 1 : count;
    if (district_ >= district_count_)
      district_ = district_count_ - 1;
  }
  void cycle_amount(int32_t delta) {
    const int64_t n = static_cast<int64_t>(kPaletteStepCount);
    int64_t next = (static_cast<int64_t>(step_) + delta) % n;
    if (next < 0) next += n;
    step_ = static_cast<size_t>(next);
  }

  // Live city state for the expansion gate (ADR 0026
  // slice 3a): shell refreshes before render/apply.
  void set_city_state(int64_t population, int64_t treasury) {
    population_ = population < 0 ? 0 : population;
    treasury_ = treasury;
  }
  ExpansionQuote expansion() const {
    return expansion_quote(district_count_, population_,
                           treasury_);
  }
  bool selected_enabled() const {
    if (selected().tool != PlayerTool::kFoundDistrict)
      return true;
    const ExpansionQuote q = expansion();
    return q.eligible && q.affordable;
  }

  // Stage the selected tool; returns queue accept/reject.
  // Counters let the UI show applied/rejected feedback and
  // let smoke evidence prove taps landed.
  bool apply(PlayerCommandQueue& queue) {
    // Expansion targets the expected new id (= current
    // count for contiguous founding ids), never the
    // selected district, and only while quote allows.
    const bool expand =
        selected().tool == PlayerTool::kFoundDistrict;
    const bool seed =
        selected().tool == PlayerTool::kSeedDistrict;
    const bool accepted =
        expand
            ? (selected_enabled() &&
               queue.push_tool(selected().tool,
                               district_count_, 0))
            : seed ? queue.push_tool(selected().tool,
                                     district_, 0)
                   : queue.push_tool(selected().tool,
                                     district_, amount());
    if (accepted) {
      ++applied_;
    } else {
      ++rejected_;
    }
    return accepted;
  }
  int64_t applied_count() const { return applied_; }
  int64_t rejected_count() const { return rejected_; }

 private:
  int32_t district_count_;
  size_t index_ = 0;
  int32_t district_ = 0;
  size_t step_ = 2;  // 100 = entry default
  int64_t population_ = 0;
  int64_t treasury_ = 0;
  int64_t applied_ = 0;
  int64_t rejected_ = 0;
};

}  // namespace astivale::sim
