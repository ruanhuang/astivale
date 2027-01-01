#pragma once
// Phase 0 P3 device-gate configuration: pure, host-testable choices.
// Instance counts are the plan's measurement points; anything else
// falls back to the tier-L target so a typo never changes a soak run.
#include <cstdint>

namespace astivale::render {

inline constexpr uint32_t kP3DefaultInstances = 12000;

inline uint32_t snap_p3_instance_count(int64_t requested) {
  if (requested == 12000 || requested == 16000 || requested == 20000)
    return static_cast<uint32_t>(requested);
  return kP3DefaultInstances;
}

// android.os.PowerManager thermal status codes (API 29+).
inline const char* thermal_status_name(int status) {
  switch (status) {
    case 0: return "NONE";
    case 1: return "LIGHT";
    case 2: return "MODERATE";
    case 3: return "SEVERE";
    case 4: return "CRITICAL";
    case 5: return "EMERGENCY";
    case 6: return "SHUTDOWN";
    default: return "UNKNOWN";
  }
}

}  // namespace astivale::render
