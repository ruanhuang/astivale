// Phase 1 core: arena + pool acceptance tests.
// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "astivale/core/apportion.hpp"
#include "astivale/core/arena.hpp"
#include "astivale/core/fixed.hpp"
#include "astivale/core/jobs.hpp"
#include "astivale/core/memory_governor.hpp"
#include <vector>

using namespace astivale::core;

int main() {
  Arena arena(4096);
  assert(arena.ok());
  void* a = arena.alloc(100);
  void* b = arena.alloc(64, 64);
  assert(a && b);
  assert(reinterpret_cast<uintptr_t>(b) % 64 == 0);
  assert(arena.used() >= 164);
  // Alignment sweep: absolute-address alignment for every power of
  // two up to 256, from odd offsets (regression: offset-only
  // alignment broke when malloc base was only 16 B aligned).
  {
    Arena sweep(65536);
    for (size_t align = 8; align <= 256; align <<= 1) {
      sweep.alloc(13);
      void* p = sweep.alloc(32, align);
      assert(p && reinterpret_cast<uintptr_t>(p) % align == 0);
    }
  }
  // Overflow is a clean nullptr, state unchanged.
  size_t before = arena.used();
  assert(arena.alloc(1 << 20) == nullptr);
  assert(arena.used() == before);
  // Bad alignment rejected.
  assert(arena.alloc(8, 3) == nullptr);
  // Array alloc + reset reuses from the start deterministically.
  int64_t* arr = arena.alloc_array<int64_t>(16);
  assert(arr);
  for (int i = 0; i < 16; ++i) arr[i] = i * i;
  size_t hw = arena.high_water();
  arena.reset();
  assert(arena.used() == 0);
  assert(arena.high_water() == hw);
  assert(arena.alloc(100) == a);

  struct Item { int64_t v = 0; };
  Pool<Item, 4> pool;
  int32_t i0 = pool.alloc();
  int32_t i1 = pool.alloc();
  int32_t i2 = pool.alloc();
  assert(i0 == 0 && i1 == 1 && i2 == 2);
  pool[i1].v = 77;
  pool.free(i1);
  assert(pool.live() == 2);
  // LIFO reuse: same sequence => same index, every run/device.
  assert(pool.alloc() == i1);
  assert(pool.alloc() == 3);
  assert(pool.alloc() == -1);  // full
  pool.free(99);               // invalid free ignored
  pool.free(-1);
  assert(pool.live() == 4);

  // parallel_for: identical result for 1/2/4/8 workers and odd counts.
  for (size_t n : {size_t{0}, size_t{1}, size_t{4095}, size_t{100003}}) {
    uint64_t reference = 0;
    for (int workers : {1, 2, 4, 8}) {
      std::vector<int64_t> v(n);
      parallel_for(n, workers, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
          v[i] = static_cast<int64_t>(rng_next(9, i) % 1000);
      });
      uint64_t h = kHashSeed;
      for (int64_t x : v) h = hash_mix(h, static_cast<uint64_t>(x));
      if (workers == 1) reference = h;
      assert(h == reference);
    }
  }

  // Memory Governor: tagged budgets and pressure thresholds.
  MemoryGovernor gov({1000, 500, 2000, 2000, 100, 100});
  assert(gov.total_budget() == 5700);
  assert(gov.pressure() == Pressure::kNormal);
  gov.add(MemTag::kSim, 800);
  assert(gov.used(MemTag::kSim) == 800);
  assert(gov.pressure() == Pressure::kElevated);  // 800 permille
  gov.add(MemTag::kRender, 1900);
  assert(gov.pressure() == Pressure::kHigh);      // 950 permille
  gov.set(MemTag::kPresentation, 2000);
  assert(gov.pressure() == Pressure::kCritical);  // 1000 permille
  assert(!gov.over_budget(MemTag::kPresentation));
  gov.add(MemTag::kPresentation, 1);
  assert(gov.over_budget(MemTag::kPresentation));
  gov.sub(MemTag::kSim, 10000);  // saturates at zero
  assert(gov.used(MemTag::kSim) == 0);

  // Stochastic rounding: exact for integers, unbiased-ish bounds,
  // deterministic per RNG key, negative clamps to 0.
  assert(stochastic_round(Fixed::from_int(5), 123) == 5);
  assert(stochastic_round(Fixed::from_raw(-1), 123) == 0);
  {
    Fixed half = Fixed::from_raw((int64_t{3} << 32) | (int64_t{1} << 31));
    int ups = 0;
    for (uint64_t k = 0; k < 10000; ++k) {
      int64_t v = stochastic_round(half, rng_next(99, k));
      assert(v == 3 || v == 4);
      ups += v == 4;
      assert(v == stochastic_round(half, rng_next(99, k)));
    }
    assert(ups > 4500 && ups < 5500);  // ~50% for frac=0.5
  }
  // Largest remainder: exact conservation + index tie-break.
  {
    std::vector<int64_t> out;
    assert(largest_remainder(10, {1, 1, 1}, &out));
    assert((out == std::vector<int64_t>{4, 3, 3}));
    assert(largest_remainder(0, {0, 0}, &out));
    assert((out == std::vector<int64_t>{0, 0}));
    assert(!largest_remainder(5, {0, 0}, &out));
    assert(!largest_remainder(-1, {1}, &out));
    for (uint64_t seed = 0; seed < 200; ++seed) {
      std::vector<int64_t> w(17);
      for (size_t i = 0; i < w.size(); ++i)
        w[i] = (int64_t)(rng_next(seed, i) % 1000);
      int64_t total = (int64_t)(rng_next(seed, 999) % 100000);
      assert(largest_remainder(total, w, &out));
      int64_t sum = 0;
      for (int64_t v : out) { assert(v >= 0); sum += v; }
      assert(sum == total);  // conservation, property-style
    }
  }

  std::printf("ALL CORE TESTS PASSED\n");
  return 0;
}