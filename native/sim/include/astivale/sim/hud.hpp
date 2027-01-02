#pragma once
// Slices 8m-8o: HUD density. District/objective lines were
// readable at founding scale but megacity figures
// (pop=1081053, treasury gaps in tens of millions) blow the
// line width on a phone. Pure integer formatting, no float,
// no sim state: values under 10000 print exact (founding
// HUD unchanged), larger values print k/M/B with up to two
// decimals, rounded half-up on magnitude, trailing zeros
// trimmed. Milli readings (utility/tier/access/edge) stay
// exact. Smoke greps only the D<n> prefix + hint suffix.
#include <cstdint>
#include <string>

namespace astivale::sim {

inline std::string format_compact(int64_t value) {
  const bool neg = value < 0;
  uint64_t mag = neg ? static_cast<uint64_t>(-(value + 1)) + 1
                     : static_cast<uint64_t>(value);
  if (mag < 10000)
    return (neg ? "-" : "") + std::to_string(mag);
  struct Unit { uint64_t scale; char suffix; };
  static constexpr Unit kUnits[] = {
      {1000ULL, 'k'}, {1000000ULL, 'M'}, {1000000000ULL, 'B'}};
  for (int i = 2; i >= 0; --i) {
    const Unit u = kUnits[i];
    if (mag < u.scale) continue;
    // Hundredths of the unit, rounded half-up; a value that
    // rounds up to the next unit (999.999k -> 1000.00k)
    // promotes instead of printing four integer digits.
    uint64_t hundredths =
        (mag / (u.scale / 100)) +
        ((mag % (u.scale / 100)) * 2 >= u.scale / 100 ? 1 : 0);
    if (hundredths >= 100000 && i < 2) {
      // Promote: recompute against the next unit up.
      const Unit up = kUnits[i + 1];
      hundredths = (mag / (up.scale / 100)) +
          ((mag % (up.scale / 100)) * 2 >= up.scale / 100
               ? 1 : 0);
      std::string out = neg ? "-" : "";
      out += std::to_string(hundredths / 100);
      const uint64_t frac = hundredths % 100;
      if (frac != 0) {
        out += '.';
        out += static_cast<char>('0' + frac / 10);
        if (frac % 10 != 0)
          out += static_cast<char>('0' + frac % 10);
      }
      out += up.suffix;
      return out;
    }
    std::string out = neg ? "-" : "";
    out += std::to_string(hundredths / 100);
    const uint64_t frac = hundredths % 100;
    if (frac != 0) {
      out += '.';
      out += static_cast<char>('0' + frac / 10);
      if (frac % 10 != 0)
        out += static_cast<char>('0' + frac % 10);
    }
    out += u.suffix;
    return out;
  }
  return std::to_string(value);  // unreachable
}

// Same fields/order/labels as the shell line it replaces;
// only large counts compact. Hint suffix appended by caller.
inline std::string district_hud_line(
    int32_t district, int64_t residents, int64_t homes,
    int64_t jobs, int64_t employed, int64_t unemployed,
    int64_t utility_milli, int64_t tier, int64_t queued,
    int64_t cells_occupied, int64_t cells_reserved,
    int64_t road_cells, int64_t road_components,
    int64_t access_milli, int64_t edge_milli) {
  std::string out = "D" + std::to_string(district);
  out += " pop=" + format_compact(residents);
  out += " homes=" + format_compact(homes);
  out += " jobs=" + format_compact(jobs);
  out += " emp=" + format_compact(employed);
  out += " unemp=" + format_compact(unemployed);
  out += " util=" + std::to_string(utility_milli);
  out += " tier=" + std::to_string(tier);
  out += " queued=" + format_compact(queued);
  // Equal cells / single road component print once:
  // the common case carries no extra information.
  out += " cells=" + format_compact(cells_occupied);
  if (cells_reserved != cells_occupied)
    out += "/" + format_compact(cells_reserved);
  out += " roads=" + format_compact(road_cells);
  if (road_components != 1)
    out += "/" + format_compact(road_components);
  out += " access=" + std::to_string(access_milli);
  out += " edge=" + std::to_string(edge_milli);
  return out;
}

// Objective line with compact gaps; next_id 0 = all complete.
inline std::string objective_hud_line(
    int32_t next_id, int64_t completed, int64_t percent,
    int64_t population_gap, int64_t treasury_gap,
    int64_t utility_gap) {
  if (next_id == 0)
    return "objective: all " + std::to_string(completed) +
           " complete";
  return "objective " + std::to_string(next_id) + " (" +
         std::to_string(percent) + "%): +" +
         format_compact(population_gap) + " pop +" +
         format_compact(treasury_gap) + " treasury +" +
         std::to_string(utility_gap) + " utility";
}

}  // namespace astivale::sim
