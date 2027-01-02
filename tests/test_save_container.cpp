// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "astivale/save/container.hpp"
using namespace astivale;
int main() {
  sim::Sim sim(42);
  std::vector<sim::Command> cmds = {
      {1, sim::CommandType::kBuildHomes, 1000},
      {1, sim::CommandType::kAddResidents, 500}};
  for (auto& c : cmds) sim.enqueue(c);
  for (int i = 0; i < 10000; ++i) sim.tick();
  auto bytes = save::encode_save(sim::snapshot_of(sim, 42), cmds);
  sim::Snapshot snap;
  std::vector<sim::Command> back;
  assert(save::decode_save(bytes.data(), bytes.size(), &snap, &back));
  assert(snap.state_hash == sim.state_hash() && back.size() == 2);
  // Snapshot v2 cohort payload survives the container unchanged.
  assert(snap.cohorts.state_hash() == sim.cohorts().state_hash());
  assert(snap.population == sim.population());
  // Corruption anywhere after the header fails closed.
  for (size_t i = 16; i < bytes.size(); ++i) {
    auto bad = bytes;
    bad[i] ^= 0x01;
    sim::Snapshot s2{9, 9, 9, 9, 9};
    std::vector<sim::Command> c2;
    assert(!save::decode_save(bad.data(), bad.size(), &s2, &c2));
    assert(s2.seed == 9);
  }
  assert(!save::decode_save(bytes.data(), bytes.size() - 1, &snap, &back));
  std::printf("SAVE CONTAINER TESTS PASSED\n");
  return 0;
}
