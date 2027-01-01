// Phase 1: parallel_for overhead measurement (spawn-per-call
// prototype). Question: what does one dispatch cost, so sim systems
// know the minimum useful grain size? Host numbers are relative
// only; the persistent pool replaces spawn-per-call later and this
// bench is the before/after yardstick. Checksum must not depend on
// worker count (P5 contract).
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "astivale/core/jobs.hpp"
#include "astivale/core/thread_pool.hpp"

namespace {
using Clock = std::chrono::steady_clock;

double bench_us(size_t count, int workers, int reps, uint64_t& sum_out) {
  std::vector<uint64_t> data(count, 0);
  auto run = [&] {
    astivale::core::parallel_for(count, workers,
        [&](size_t b, size_t e) {
          for (size_t i = b; i < e; ++i) data[i] = i * 2654435761ull;
        });
  };
  run();  // warm
  auto t0 = Clock::now();
  for (int r = 0; r < reps; ++r) run();
  auto t1 = Clock::now();
  uint64_t s = 0;
  for (uint64_t v : data) s += v;
  sum_out = s;
  return std::chrono::duration<double, std::micro>(t1 - t0).count() / reps;
}
}  // namespace

int main(int argc, char** argv) {
  const bool quick = argc > 1 && std::strcmp(argv[1], "--quick") == 0;
  const size_t counts[] = {4096, 65536, 1048576};
  const int workers_list[] = {1, 2, 4, 8};
  int fails = 0;
  for (size_t count : counts) {
    uint64_t ref = 0;
    for (int w : workers_list) {
      uint64_t sum = 0;
      int reps = quick ? 3 : (count >= 1048576 ? 50 : 500);
      double us = bench_us(count, w, reps, sum);
      if (w == 1) ref = sum;
      if (sum != ref) { std::printf("FAIL checksum count=%zu w=%d\n", count, w); ++fails; }
      std::printf("jobs count=%zu workers=%d %.1f us/dispatch checksum=%016llx\n",
                  count, w, us, static_cast<unsigned long long>(sum));
    }
  }
  // Persistent pool, same workload: dispatch overhead comparison.
  for (size_t count : counts) {
    uint64_t ref = 0;
    for (int w : workers_list) {
      astivale::core::ThreadPool pool(w);
      std::vector<uint64_t> data(count, 0);
      auto run = [&] {
        pool.parallel_for(count, [&](size_t b, size_t e) {
          for (size_t i = b; i < e; ++i) data[i] = i * 2654435761ull;
        });
      };
      run();
      int reps = quick ? 3 : (count >= 1048576 ? 50 : 500);
      auto t0 = Clock::now();
      for (int r = 0; r < reps; ++r) run();
      auto t1 = Clock::now();
      uint64_t sum = 0;
      for (uint64_t v : data) sum += v;
      if (w == 1) ref = sum;
      if (sum != ref) { std::printf("FAIL pool checksum count=%zu w=%d\n", count, w); ++fails; }
      double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / reps;
      std::printf("pool count=%zu workers=%d %.1f us/dispatch checksum=%016llx\n",
                  count, w, us, static_cast<unsigned long long>(sum));
    }
  }
  std::printf(fails ? "jobs_bench FAIL %d\n" : "jobs_bench OK\n", fails);
  return fails ? 1 : 0;
}
