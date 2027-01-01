// P3 config: exact measurement points only, tier-L fallback, thermal
// names cover every PowerManager code plus out-of-range input.
#include <cstdio>
#include <string>

#include "astivale/render/p3_config.hpp"

int main() {
  using namespace astivale::render;
  int fails = 0;
  auto check = [&](bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++fails; }
  };
  check(snap_p3_instance_count(12000) == 12000, "12k kept");
  check(snap_p3_instance_count(16000) == 16000, "16k kept");
  check(snap_p3_instance_count(20000) == 20000, "20k kept");
  check(snap_p3_instance_count(0) == 12000, "0 -> default");
  check(snap_p3_instance_count(-5) == 12000, "negative -> default");
  check(snap_p3_instance_count(15000) == 12000, "off-point -> default");
  check(snap_p3_instance_count(999999) == 12000, "huge -> default");
  const char* names[] = {"NONE","LIGHT","MODERATE","SEVERE",
                         "CRITICAL","EMERGENCY","SHUTDOWN"};
  for (int i = 0; i < 7; ++i)
    check(std::string(thermal_status_name(i)) == names[i], "thermal name");
  check(std::string(thermal_status_name(7)) == "UNKNOWN", "thermal 7");
  check(std::string(thermal_status_name(-1)) == "UNKNOWN", "thermal -1");
  std::printf(fails ? "p3_config FAIL %d\n" : "p3_config OK\n", fails);
  return fails ? 1 : 0;
}
