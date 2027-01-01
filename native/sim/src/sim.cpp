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
}  // namespace

void Sim::tick() {
  ++tick_;
  std::vector<Command> rest;
  for (const Command& c : pending_) {
    if (c.tick > tick_) { rest.push_back(c); continue; }
    switch (c.type) {
      case CommandType::kAddResidents:
        population_ = clamped_add(population_, c.amount); break;
      case CommandType::kBuildHomes:
        homes_ = clamped_add(homes_, c.amount); break;
    }
  }
  pending_.swap(rest);
  // Deterministic monthly-style drift: births minus deaths from RNG,
  // capped by housing. Integer only.
  if (tick_ % 3600 == 0 && population_ > 0) {
    uint64_t r = core::rng_next(seed_, tick_);
    int64_t delta = static_cast<int64_t>(r % 21) - 10;  // -10..+10 per 1000
    int64_t change = population_ * delta / 1000;
    population_ = std::max<int64_t>(0, population_ + change);
    int64_t capacity = homes_ * 3;
    if (capacity > 0) population_ = std::min(population_, capacity);
  }
}

uint64_t Sim::state_hash() const {
  uint64_t h = core::kHashSeed;
  h = core::hash_mix(h, seed_);
  h = core::hash_mix(h, tick_);
  h = core::hash_mix(h, static_cast<uint64_t>(population_));
  h = core::hash_mix(h, static_cast<uint64_t>(homes_));
  return h;
}

}  // namespace astivale::sim
