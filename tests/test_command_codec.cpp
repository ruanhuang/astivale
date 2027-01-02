// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "astivale/sim/command_codec.hpp"
using namespace astivale::sim;
int main() {
  std::vector<Command> cmds = {
      {1, CommandType::kBuildHomes, 1000},
      {1, CommandType::kAddResidents, 500},
      {5000, CommandType::kAddResidents, -25},
      {6000, CommandType::kAddJobs, 300},
      {7000, CommandType::kAddResidents, 250, 5},
      {8000, CommandType::kAddFoodCapacity, 900},
      {8000, CommandType::kAddHealthCapacity, 450},
      {8000, CommandType::kAddEducationCapacity, -50},
      // Per-district built state (ADR 0004) replays identically.
      {8100, CommandType::kBuildHomes, 800, 5},
      {8100, CommandType::kAddJobs, 400, 5},
      {8100, CommandType::kAddFoodCapacity, 700, 5},
      {8200, CommandType::kSetIncomeTaxPerMille, 150, 0},
      {8300, CommandType::kMaintainTransport, 5000, 5},
      {8400, CommandType::kMaintainGreen, 250, 0},
      {8500, CommandType::kSetPropertyTaxMilliPerHome, 2500, 0},
      {8600, CommandType::kCancelConstruction, 3, 0},
      {8700, CommandType::kZoneResidential, 5000, 2},
      {8800, CommandType::kAddPowerCapacity, 1200, 2},
      {8900, CommandType::kAddWaterCapacity, -300, 2},
  };
  auto bytes = encode_command_log(42, cmds);
  assert(bytes.size() == 24 + 19 * 24);  // v2 records
  uint64_t seed = 0;
  std::vector<Command> back;
  assert(decode_command_log(bytes.data(), bytes.size(), &seed, &back));
  assert(seed == 42 && back.size() == 19);
  assert(back[11].type == CommandType::kSetIncomeTaxPerMille &&
         back[11].amount == 150);
  assert(back[12].type == CommandType::kMaintainTransport &&
         back[12].amount == 5000 && back[12].district == 5);
  assert(back[13].type == CommandType::kMaintainGreen &&
         back[13].amount == 250);
  assert(back[14].type ==
             CommandType::kSetPropertyTaxMilliPerHome &&
         back[14].amount == 2500);
  assert(back[15].type == CommandType::kCancelConstruction &&
         back[15].amount == 3);
  assert(back[16].type == CommandType::kZoneResidential &&
         back[16].amount == 5000 && back[16].district == 2);
  assert(back[17].type == CommandType::kAddPowerCapacity &&
         back[17].amount == 1200 && back[17].district == 2);
  assert(back[18].type == CommandType::kAddWaterCapacity &&
         back[18].amount == -300);
  assert(back[3].type == CommandType::kAddJobs && back[3].amount == 300);
  assert(back[4].district == 5 && back[4].amount == 250);
  assert(back[5].type == CommandType::kAddFoodCapacity &&
         back[5].amount == 900);
  assert(back[7].type == CommandType::kAddEducationCapacity &&
         back[7].amount == -50);
  assert(back[2].tick == 5000 && back[2].amount == -25);
  assert(back[8].district == 5 &&
         back[8].type == CommandType::kBuildHomes &&
         back[10].district == 5 &&
         back[10].type == CommandType::kAddFoodCapacity);
  // Replay through codec yields identical hash to direct enqueue.
  auto run = [](uint64_t s, const std::vector<Command>& cs) {
    Sim sim(s);
    for (auto& c : cs) sim.enqueue(c);
    for (int i = 0; i < 100000; ++i) sim.tick();
    return sim.state_hash();
  };
  assert(run(42, cmds) == run(seed, back));
  // Fail closed: truncation, bad magic, unknown type, trailing byte.
  std::vector<Command> sentinel = {{9, CommandType::kBuildHomes, 9}};
  auto out = sentinel;
  assert(!decode_command_log(bytes.data(), bytes.size() - 1, &seed, &out));
  assert(out.size() == 1 && out[0].tick == 9);
  auto bad = bytes; bad[0] = 'X';
  assert(!decode_command_log(bad.data(), bad.size(), &seed, &out));
  bad = bytes; bad[24 + 8] = 99;
  assert(!decode_command_log(bad.data(), bad.size(), &seed, &out));
  bad = bytes; bad.push_back(0);
  assert(!decode_command_log(bad.data(), bad.size(), &seed, &out));
  // v1 log (20-byte records) still decodes, district defaults 0.
  {
    std::vector<uint8_t> v1 = {'A','V','C','L',1,0,0,0};
    auto put64 = [&](uint64_t v) {
      for (int i = 0; i < 8; ++i) v1.push_back(uint8_t(v >> (8*i)));
    };
    put64(42); put64(1); put64(1);
    v1.insert(v1.end(), {2,0,0,0});  // kBuildHomes
    put64(1000);
    assert(decode_command_log(v1.data(), v1.size(), &seed, &out));
    assert(out.size() == 1 && out[0].district == 0 && out[0].amount == 1000);
    // Negative district in v2 fails closed.
    auto neg = bytes;
    neg[24 + 4*24 + 12] = 0xFF; neg[24 + 4*24 + 13] = 0xFF;
    neg[24 + 4*24 + 14] = 0xFF; neg[24 + 4*24 + 15] = 0xFF;
    assert(!decode_command_log(neg.data(), neg.size(), &seed, &out));
  }
  // Empty log round-trips.
  auto empty = encode_command_log(7, {});
  assert(decode_command_log(empty.data(), empty.size(), &seed, &out));
  assert(seed == 7 && out.empty());
  // ADR 0023 slice 2a: road commands round-trip
  // (packed endpoints survive the log exactly).
  {
    std::vector<Command> roads = {
        {10, CommandType::kPaveRoad,
         pack_road_segment(2, 5, 6, 8), 3},
        {11, CommandType::kDemolishRoad, 6 + 64 * 8, 3}};
    auto rb = encode_command_log(9, roads);
    assert(decode_command_log(rb.data(), rb.size(),
                              &seed, &out));
    assert(seed == 9 && out.size() == 2);
    assert(out[0].type == CommandType::kPaveRoad &&
           out[0].amount == roads[0].amount &&
           out[0].district == 3);
    assert(out[1].type == CommandType::kDemolishRoad &&
           out[1].amount == roads[1].amount);
  }
  // ADR 0026 slice 2: found-district round-trips.
  {
    std::vector<Command> expand = {
        {12, CommandType::kFoundDistrict, 0, 2}};
    auto eb = encode_command_log(9, expand);
    assert(decode_command_log(eb.data(), eb.size(),
                              &seed, &out));
    assert(out.size() == 1 &&
           out[0].type == CommandType::kFoundDistrict &&
           out[0].district == 2 && out[0].amount == 0);
  }
  std::printf("COMMAND CODEC TESTS PASSED\n");
  return 0;
}
