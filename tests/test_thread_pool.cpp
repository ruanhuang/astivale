// ThreadPool: results identical for 1..8 workers, edge counts,
// many back-to-back dispatches (generation/wakeup correctness).
#include <cstdint>
#include <cstdio>
#include <vector>

#include "astivale/core/thread_pool.hpp"

int main() {
  int fails = 0;
  auto check = [&](bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++fails; }
  };
  const size_t counts[] = {0, 1, 100, 4095, 4096, 65536, 1000003};
  for (size_t count : counts) {
    uint64_t ref = 0;
    for (int w = 1; w <= 8; ++w) {
      astivale::core::ThreadPool pool(w);
      std::vector<uint64_t> data(count, 0);
      for (int rep = 0; rep < 20; ++rep) {
        pool.parallel_for(count, [&](size_t b, size_t e) {
          for (size_t i = b; i < e; ++i) data[i] = i * 2654435761ull + rep;
        });
      }
      uint64_t s = 0;
      for (uint64_t v : data) s += v;
      if (w == 1) ref = s;
      check(s == ref, "worker-invariant checksum");
      check(pool.workers() == w, "worker count");
    }
  }
  std::printf(fails ? "thread_pool FAIL %d\n" : "thread_pool OK\n", fails);
  return fails ? 1 : 0;
}
