// Phase 0 P5 extension: determinism under replay and thread count.
//
// Acceptance criteria:
//  1. Replay: a command log serialized to bytes and re-applied tick by
//     tick reproduces the exact checkpoint hashes of the original run
//     (plan section 17.5: snapshot + command-log replay).
//  2. Thread-count independence: a partitioned cohort update with a
//     fixed-order integer reduction hashes identically for 1/2/4/8
//     workers. This validates the parallel pattern the sim will use;
//     the current Sim itself is still single-threaded.
// Cross-arch (x64 vs arm64) hash equality remains unverified until an
// arm64 run exists; integer/fixed-point only is the mitigation.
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
#include <thread>
#include <vector>
#include "astivale/sim/sim.hpp"
#include "astivale/core/thread_pool.hpp"

using namespace astivale;

namespace {

constexpr uint64_t kSeed = 42;
constexpr int kTicks = 100000;
constexpr int kCheckpointEvery = 10000;

// Deterministic pseudo-random command log: 200 commands over the run.
std::vector<sim::Command> make_log() {
  std::vector<sim::Command> log;
  for (uint64_t i = 0; i < 200; ++i) {
    uint64_t r = core::rng_next(kSeed, 1000 + i);
    sim::Command c;
    c.tick = 1 + (r % (kTicks - 1));
    c.type = (r & 1) ? sim::CommandType::kBuildHomes
                     : sim::CommandType::kAddResidents;
    c.amount = static_cast<int64_t>((r >> 8) % 500);
    log.push_back(c);
  }
  return log;
}

// Fixed 24-byte little-endian record per command (tick, type, amount).
std::vector<uint8_t> serialize(const std::vector<sim::Command>& log) {
  std::vector<uint8_t> out;
  for (const sim::Command& c : log) {
    uint64_t words[3] = {c.tick, static_cast<uint64_t>(c.type),
                         static_cast<uint64_t>(c.amount)};
    for (uint64_t w : words)
      for (int i = 0; i < 8; ++i) out.push_back(uint8_t(w >> (i * 8)));
  }
  return out;
}

std::vector<sim::Command> deserialize(const std::vector<uint8_t>& bytes) {
  assert(bytes.size() % 24 == 0);
  std::vector<sim::Command> log;
  for (size_t off = 0; off < bytes.size(); off += 24) {
    uint64_t words[3] = {0, 0, 0};
    for (int w = 0; w < 3; ++w)
      for (int i = 0; i < 8; ++i)
        words[w] |= uint64_t(bytes[off + w * 8 + i]) << (i * 8);
    sim::Command c;
    c.tick = words[0];
    c.type = static_cast<sim::CommandType>(words[1]);
    c.amount = static_cast<int64_t>(words[2]);
    log.push_back(c);
  }
  return log;
}

std::vector<uint64_t> run_upfront(const std::vector<sim::Command>& log) {
  sim::Sim s(kSeed);
  for (const sim::Command& c : log) s.enqueue(c);
  std::vector<uint64_t> hashes;
  for (int t = 1; t <= kTicks; ++t) {
    s.tick();
    if (t % kCheckpointEvery == 0) hashes.push_back(s.state_hash());
  }
  return hashes;
}

std::vector<uint64_t> run_replay(const std::vector<sim::Command>& log) {
  sim::Sim s(kSeed);
  std::vector<uint64_t> hashes;
  for (int t = 1; t <= kTicks; ++t) {
    for (const sim::Command& c : log)
      if (c.tick == static_cast<uint64_t>(t)) s.enqueue(c);
    s.tick();
    if (t % kCheckpointEvery == 0) hashes.push_back(s.state_hash());
  }
  return hashes;
}

// Partitioned cohort update: each cohort evolves by counter RNG only,
// workers write disjoint slices, reduction is fixed-order integer sum.
uint64_t cohort_hash(int workers) {
  constexpr int kCohorts = 100000;
  constexpr int kRounds = 50;
  std::vector<int64_t> cohorts(kCohorts);
  for (int i = 0; i < kCohorts; ++i)
    cohorts[i] = static_cast<int64_t>(core::rng_next(kSeed, i) % 1000);
  // One persistent pool reused across rounds (Phase 1 pattern).
  core::ThreadPool pool(workers);
  for (int round = 0; round < kRounds; ++round) {
    pool.parallel_for(kCohorts, [&](size_t begin, size_t end) {
      for (size_t i = begin; i < end; ++i) {
        uint64_t r = core::rng_next(kSeed, uint64_t(round) * kCohorts + i);
        int64_t delta = static_cast<int64_t>(r % 21) - 10;
        cohorts[i] += cohorts[i] * delta / 1000;
        if (cohorts[i] < 0) cohorts[i] = 0;
      }
    });
  }
  uint64_t h = core::kHashSeed;
  for (int64_t v : cohorts) h = core::hash_mix(h, static_cast<uint64_t>(v));
  return h;
}

}  // namespace

int main() {
  std::vector<sim::Command> log = make_log();
  std::vector<sim::Command> restored = deserialize(serialize(log));
  assert(restored.size() == log.size());
  for (size_t i = 0; i < log.size(); ++i) {
    assert(restored[i].tick == log[i].tick);
    assert(restored[i].type == log[i].type);
    assert(restored[i].amount == log[i].amount);
  }

  std::vector<uint64_t> original = run_upfront(log);
  std::vector<uint64_t> replayed = run_replay(restored);
  assert(original == replayed);
  std::printf("replay: %zu checkpoints identical, final hash %016llx\n",
              original.size(), (unsigned long long)original.back());

  uint64_t reference = cohort_hash(1);
  for (int workers : {2, 4, 8}) {
    uint64_t h = cohort_hash(workers);
    std::printf("cohorts workers=%d hash=%016llx\n", workers,
                (unsigned long long)h);
    assert(h == reference);
  }
  std::printf("ALL DETERMINISM TESTS PASSED\n");
  return 0;
}
