// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "astivale/core/log.hpp"
using namespace astivale::core;
int main() {
  LogRing<4> log;
  assert(log.push(LogLevel::kInfo, 10, "sim", "start"));
  assert(log.push(LogLevel::kWarn, 11, "sim", "slow"));
  assert(log.size() == 2 && log.dropped() == 0);
  assert(log.at(0).seq == 0 && log.at(1).seq == 1);
  assert(std::strcmp(log.at(0).message, "start") == 0);
  log.set_min_level(LogLevel::kWarn);
  assert(!log.push(LogLevel::kDebug, 12, "sim", "hidden"));
  assert(log.size() == 2);
  log.set_min_level(LogLevel::kDebug);
  for (int i = 0; i < 5; ++i)
    assert(log.push(LogLevel::kError, 20 + i, "x", "boom"));
  assert(log.size() == 4);
  assert(log.dropped() == 3);  // 2 + 5 pushed, 4 retained
  assert(log.at(0).seq == 3 && log.at(3).seq == 6);
  // Truncation keeps NUL termination.
  LogRing<2> small;
  std::string long_msg(500, 'a');
  assert(small.push(LogLevel::kInfo, 0, "verylongtagname-over", long_msg.c_str()));
  assert(std::strlen(small.at(0).tag) == 15);
  assert(std::strlen(small.at(0).message) == 111);
  assert(std::strcmp(log_level_name(LogLevel::kError), "ERROR") == 0);
  std::printf("LOG TESTS PASSED\n");
  return 0;
}
