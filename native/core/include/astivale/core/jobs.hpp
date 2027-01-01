#pragma once
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace astivale::core {

// Phase 1 job interface (prototype): deterministic parallel_for.
// Contract: fn(begin, end) must write only inside [begin, end) and
// read only state that is immutable during the call. Partitioning is
// fixed contiguous slices; results must not depend on worker count
// (P5 pattern). A persistent thread pool replaces spawn-per-call in
// Phase 1 proper; the interface stays.
// Measured 2027-01-01 host (bench/jobs_bench.cpp): spawn-per-call
// costs ~46 us at 2 workers to ~370 us at 8 for tiny work and only
// beats serial at ~1M trivial items. Until the pool lands, callers
// must keep grains large (>= 256k items or heavy per-item work).
// core::ThreadPool (thread_pool.hpp) measures ~5-21 us/dispatch on
// the same host bench; prefer it for repeated dispatch.
template <typename Fn>
void parallel_for(size_t count, int workers, Fn&& fn) {
  if (count == 0) return;
  if (workers <= 1 || count < 4096) {
    fn(size_t{0}, count);
    return;
  }
  size_t w = static_cast<size_t>(workers);
  size_t per = (count + w - 1) / w;
  std::vector<std::thread> pool;
  pool.reserve(w - 1);
  for (size_t i = 1; i < w; ++i) {
    size_t begin = i * per;
    if (begin >= count) break;
    size_t end = begin + per < count ? begin + per : count;
    pool.emplace_back([&fn, begin, end] { fn(begin, end); });
  }
  fn(size_t{0}, per < count ? per : count);
  for (auto& t : pool) t.join();
}

}  // namespace astivale::core
