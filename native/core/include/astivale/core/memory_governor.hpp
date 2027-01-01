#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace astivale::core {

// Memory Governor skeleton (master plan: self-monitoring because
// Android 14+ sends no foreground low-memory warning). Tagged byte
// budgets; pressure level drives shedding order in later phases
// (presentation caches first, sim state never). Pure accounting:
// no allocation, deterministic, host-testable.
enum class MemTag : size_t {
  kSim = 0,
  kSave,
  kPresentation,
  kRender,
  kAudio,
  kOther,
  kCount
};

enum class Pressure : int { kNormal = 0, kElevated, kHigh, kCritical };

class MemoryGovernor {
 public:
  // Budgets in bytes per tag; total budget is their sum.
  explicit MemoryGovernor(std::array<size_t, size_t(MemTag::kCount)> budgets)
      : budgets_(budgets) {}

  void add(MemTag tag, size_t bytes) { used_[size_t(tag)] += bytes; }
  void sub(MemTag tag, size_t bytes) {
    size_t& u = used_[size_t(tag)];
    u = bytes > u ? 0 : u - bytes;
  }
  void set(MemTag tag, size_t bytes) { used_[size_t(tag)] = bytes; }

  size_t used(MemTag tag) const { return used_[size_t(tag)]; }
  size_t budget(MemTag tag) const { return budgets_[size_t(tag)]; }
  size_t total_used() const {
    size_t t = 0;
    for (size_t u : used_) t += u;
    return t;
  }
  size_t total_budget() const {
    size_t t = 0;
    for (size_t b : budgets_) t += b;
    return t;
  }
  // Worst tag utilisation in permille (integer, deterministic).
  int worst_permille() const {
    int worst = 0;
    for (size_t i = 0; i < used_.size(); ++i) {
      if (budgets_[i] == 0) continue;
      int p = static_cast<int>(used_[i] * 1000 / budgets_[i]);
      if (p > worst) worst = p;
    }
    return worst;
  }
  Pressure pressure() const {
    int p = worst_permille();
    if (p >= 1000) return Pressure::kCritical;
    if (p >= 900) return Pressure::kHigh;
    if (p >= 750) return Pressure::kElevated;
    return Pressure::kNormal;
  }
  bool over_budget(MemTag tag) const {
    return budgets_[size_t(tag)] > 0 && used(tag) > budget(tag);
  }

 private:
  std::array<size_t, size_t(MemTag::kCount)> budgets_{};
  std::array<size_t, size_t(MemTag::kCount)> used_{};
};

}  // namespace astivale::core
