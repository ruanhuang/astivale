#include <cassert>
#include <cstdio>
#include "astivale/sim/command_codec.hpp"
using namespace astivale::sim;
int main() {
  std::vector<Command> cmds = {
      {1, CommandType::kBuildHomes, 1000},
      {1, CommandType::kAddResidents, 500},
      {5000, CommandType::kAddResidents, -25},
  };
  auto bytes = encode_command_log(42, cmds);
  assert(bytes.size() == 24 + 3 * 20);
  uint64_t seed = 0;
  std::vector<Command> back;
  assert(decode_command_log(bytes.data(), bytes.size(), &seed, &back));
  assert(seed == 42 && back.size() == 3);
  assert(back[2].tick == 5000 && back[2].amount == -25);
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
  // Empty log round-trips.
  auto empty = encode_command_log(7, {});
  assert(decode_command_log(empty.data(), empty.size(), &seed, &out));
  assert(seed == 7 && out.empty());
  std::printf("COMMAND CODEC TESTS PASSED\n");
  return 0;
}
