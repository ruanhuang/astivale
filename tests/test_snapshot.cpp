#include <cassert>
#include <cstdio>
#include "astivale/sim/snapshot.hpp"
using namespace astivale::sim;
int main() {
  Sim sim(42);
  sim.enqueue({1, CommandType::kBuildHomes, 1000});
  sim.enqueue({1, CommandType::kAddResidents, 500});
  for (int i = 0; i < 10000; ++i) sim.tick();
  Snapshot snap = snapshot_of(sim, 42);
  auto bytes = encode_snapshot(snap);
  assert(bytes.size() == 48);
  Snapshot back;
  assert(decode_snapshot(bytes.data(), bytes.size(), &back));
  assert(back.tick == 10000 && back.homes == 1000);
  assert(back.population == sim.population());
  assert(back.state_hash == sim.state_hash());
  // Any single-byte corruption in payload/hash must fail closed.
  for (size_t i = 8; i < bytes.size(); ++i) {
    auto bad = bytes;
    bad[i] ^= 0xFF;
    Snapshot out{1, 2, 3, 4, 5};
    assert(!decode_snapshot(bad.data(), bad.size(), &out));
    assert(out.seed == 1 && out.tick == 2);
  }
  assert(!decode_snapshot(bytes.data(), bytes.size() - 1, &back));
  // Restore + continue must match the original continuing, including
  // a future command enqueued on both.
  Sim restored = Sim::restore(back.seed, back.tick, back.population,
                              back.homes);
  assert(restored.state_hash() == sim.state_hash());
  sim.enqueue({20000, CommandType::kAddResidents, 100});
  restored.enqueue({20000, CommandType::kAddResidents, 100});
  for (int i = 0; i < 50000; ++i) { sim.tick(); restored.tick(); }
  assert(restored.state_hash() == sim.state_hash());
  assert(restored.population() == sim.population());
  std::printf("SNAPSHOT TESTS PASSED\n");
  return 0;
}
