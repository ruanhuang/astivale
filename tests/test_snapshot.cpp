#include <cassert>
#include <cstdio>
#include "astivale/sim/snapshot.hpp"
using namespace astivale::sim;
int main() {
  Sim sim(42);
  sim.enqueue({1, CommandType::kBuildHomes, 1000});
  sim.enqueue({1, CommandType::kAddResidents, 500});
  sim.enqueue({1, CommandType::kAddJobs, 200});
  sim.enqueue({1, CommandType::kAddFoodCapacity, 600});
  sim.enqueue({1, CommandType::kAddHealthCapacity, 300});
  sim.enqueue({1, CommandType::kAddEducationCapacity, 150});
  for (int i = 0; i < 10000; ++i) sim.tick();
  Snapshot snap = snapshot_of(sim, 42);
  auto bytes = encode_snapshot(snap);
  assert(bytes.size() > 80 && bytes[4] == 4);  // v4 + cohort payload
  Snapshot back;
  assert(decode_snapshot(bytes.data(), bytes.size(), &back));
  assert(back.tick == 10000 && back.homes == 1000 && back.jobs == 200);
  assert(back.services.food_capacity == 600 &&
         back.services.health_capacity == 300 &&
         back.services.education_capacity == 150);
  assert(back.population == sim.population());
  assert(back.state_hash == sim.state_hash());
  // Any single-byte corruption in payload/hash must fail closed.
  for (size_t i = 8; i < bytes.size(); ++i) {
    auto bad = bytes;
    bad[i] ^= 0xFF;
    Snapshot out;
    out.seed = 1; out.tick = 2;
    assert(!decode_snapshot(bad.data(), bad.size(), &out));
    assert(out.seed == 1 && out.tick == 2);
  }
  assert(!decode_snapshot(bytes.data(), bytes.size() - 1, &back));
  // Restore + continue must match the original continuing, including
  // a future command enqueued on both.
  assert(back.cohorts.state_hash() == sim.cohorts().state_hash());
  Sim restored = Sim::restore(back.seed, back.tick, back.cohorts,
                              back.homes, back.jobs, back.services);
  assert(restored.state_hash() == sim.state_hash());
  sim.enqueue({20000, CommandType::kAddResidents, 100});
  restored.enqueue({20000, CommandType::kAddResidents, 100});
  for (int i = 0; i < 50000; ++i) { sim.tick(); restored.tick(); }
  assert(restored.state_hash() == sim.state_hash());
  assert(restored.population() == sim.population());
  // v1 migration fixture: seed 42, tick 10000, pop 500, homes 1000,
  // old scalar hash. Decodes to one founding cohort (employed 300)
  // and re-encodes as v2 that round-trips.
  const uint8_t v1[] = {65,86,83,83,1,0,0,0,42,0,0,0,0,0,0,0,16,39,0,0,
      0,0,0,0,244,1,0,0,0,0,0,0,232,3,0,0,0,0,0,0,172,178,168,49,30,
      120,156,116};
  Snapshot mig;
  assert(decode_snapshot(v1, sizeof(v1), &mig));
  assert(mig.population == 500 && mig.homes == 1000 && mig.tick == 10000);
  assert(mig.cohorts.size() == 1 && mig.cohorts.residents[0] == 500);
  assert(mig.cohorts.employed[0] == 300 && mig.cohorts.income[0] == 0);
  Sim mig_sim = Sim::restore(mig.seed, mig.tick, mig.cohorts, mig.homes);
  assert(mig_sim.state_hash() == mig.state_hash);
  auto v2 = encode_snapshot(mig);
  Snapshot mig2;
  assert(!v2.empty() && decode_snapshot(v2.data(), v2.size(), &mig2));
  assert(mig2.state_hash == mig.state_hash);
  // v2 migration: hand-built v2 bytes (no jobs field, v2 hash)
  // decode with jobs=0 and re-encode as v3 round-tripping.
  {
    Snapshot v2snap = mig;  // jobs=0, cohorts from v1 migration
    std::vector<uint8_t> v2b = {'A','V','S','S',2,0,0,0};
    auto put64 = [&](uint64_t v) {
      for (int i = 0; i < 8; ++i) v2b.push_back(uint8_t(v >> (8*i)));
    };
    put64(v2snap.seed); put64(v2snap.tick);
    put64(uint64_t(v2snap.population)); put64(uint64_t(v2snap.homes));
    put64(snapshot_hash_v2(v2snap));
    auto payload = encode_cohort_snapshot(v2snap.cohorts);
    v2b.insert(v2b.end(), payload.begin(), payload.end());
    Snapshot migv2;
    assert(decode_snapshot(v2b.data(), v2b.size(), &migv2));
    assert(migv2.jobs == 0 && migv2.state_hash == mig.state_hash);
    auto v3 = encode_snapshot(migv2);
    Snapshot migv3;
    assert(!v3.empty() && v3[4] == 4);
    assert(decode_snapshot(v3.data(), v3.size(), &migv3));
    assert(migv3.state_hash == mig.state_hash);
    // v3 migration: hand-built v3 bytes (jobs, no services, v3
    // hash) decode with services=0 and re-hash under v4.
    std::vector<uint8_t> v3b = {'A','V','S','S',3,0,0,0};
    auto put64b = [&](uint64_t v) {
      for (int i = 0; i < 8; ++i) v3b.push_back(uint8_t(v >> (8*i)));
    };
    put64b(v2snap.seed); put64b(v2snap.tick);
    put64b(uint64_t(v2snap.population)); put64b(uint64_t(v2snap.homes));
    put64b(0);  // jobs
    put64b(snapshot_hash_v3(v2snap));
    v3b.insert(v3b.end(), payload.begin(), payload.end());
    Snapshot migv3b;
    assert(decode_snapshot(v3b.data(), v3b.size(), &migv3b));
    assert(migv3b.services.food_capacity == 0 &&
           migv3b.state_hash == mig.state_hash);
    v3b[55] ^= 0xFF;  // corrupt v3 hash: fails closed
    assert(!decode_snapshot(v3b.data(), v3b.size(), &migv3b));
    v2b[47] ^= 0xFF;  // corrupt v2 hash: fails closed
    assert(!decode_snapshot(v2b.data(), v2b.size(), &migv3));
  }
  // Corrupt v1 hash fails closed.
  uint8_t bad_v1[sizeof(v1)];
  for (size_t i = 0; i < sizeof(v1); ++i) bad_v1[i] = v1[i];
  bad_v1[47] ^= 0xFF;
  assert(!decode_snapshot(bad_v1, sizeof(bad_v1), &mig2));
  std::printf("SNAPSHOT TESTS PASSED\n");
  return 0;
}
