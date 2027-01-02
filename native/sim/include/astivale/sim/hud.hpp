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

// Slice 8ah: HUD language. Kotlin UI already switches
// VI/EN by locale; native district/objective lines were
// English-only. Labels localise, hint suffix keys stay
// stable English (smoke greps + log evidence). Default
// English keeps every existing caller/test byte-equal.
enum class HudLang : int32_t { kEn = 0, kVi = 1 };
inline HudLang hud_lang_from_code(int32_t code) {
  return code == 1 ? HudLang::kVi : HudLang::kEn;
}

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
    int64_t access_milli, int64_t edge_milli,
    HudLang lang = HudLang::kEn) {
  const bool vi = lang == HudLang::kVi;
  std::string out = "D" + std::to_string(district);
  out += (vi ? " dân=" : " pop=") + format_compact(residents);
  out += (vi ? " nhà=" : " homes=") + format_compact(homes);
  out += (vi ? " việc=" : " jobs=") + format_compact(jobs);
  out += (vi ? " có-việc=" : " emp=") + format_compact(employed);
  out += (vi ? " thất-nghiệp=" : " unemp=") +
         format_compact(unemployed);
  out += (vi ? " hài-lòng=" : " util=") +
         std::to_string(utility_milli);
  out += (vi ? " mức=" : " tier=") + std::to_string(tier);
  out += (vi ? " đang-xây=" : " queued=") +
         format_compact(queued);
  // Equal cells / single road component print once:
  // the common case carries no extra information.
  out += (vi ? " ô=" : " cells=") + format_compact(cells_occupied);
  if (cells_reserved != cells_occupied)
    out += "/" + format_compact(cells_reserved);
  out += (vi ? " đường=" : " roads=") + format_compact(road_cells);
  if (road_components != 1)
    out += "/" + format_compact(road_components);
  out += (vi ? " tiếp-cận=" : " access=") +
         std::to_string(access_milli);
  out += (vi ? " ven=" : " edge=") + std::to_string(edge_milli);
  return out;
}

// Objective line with compact gaps; next_id 0 = all complete.
inline std::string objective_hud_line(
    int32_t next_id, int64_t completed, int64_t percent,
    int64_t population_gap, int64_t treasury_gap,
    int64_t utility_gap, HudLang lang = HudLang::kEn) {
  if (lang == HudLang::kVi) {
    if (next_id == 0)
      return "mục tiêu: xong cả " +
             std::to_string(completed);
    return "mục tiêu " + std::to_string(next_id) + " (" +
           std::to_string(percent) + "%): +" +
           format_compact(population_gap) + " dân +" +
           format_compact(treasury_gap) + " ngân sách +" +
           std::to_string(utility_gap) + " hài lòng";
  }
  if (next_id == 0)
    return "objective: all " + std::to_string(completed) +
           " complete";
  return "objective " + std::to_string(next_id) + " (" +
         std::to_string(percent) + "%): +" +
         format_compact(population_gap) + " pop +" +
         format_compact(treasury_gap) + " treasury +" +
         std::to_string(utility_gap) + " utility";
}

// Slice 8bb in-game date: 3600 ticks = one game month
// (game_clock.hpp), 12 months = one year, both 1-based.
// Hostile/negative ticks clamp to Year 1 Month 1. Pure
// presentation; sim state and saves unchanged.
inline std::string city_date_line(int64_t tick,
                                  HudLang lang = HudLang::kEn) {
  const int64_t months = tick > 0 ? tick / 3600 : 0;
  const int64_t year = months / 12 + 1;
  const int64_t month = months % 12 + 1;
  if (lang == HudLang::kVi)
    return "Năm " + std::to_string(year) + " Tháng " +
           std::to_string(month);
  return "Year " + std::to_string(year) + " Month " +
         std::to_string(month);
}

// Slice 8bk budget trend: last monthly net as a signed
// compact per-month figure beside the treasury, so the
// player sees whether the city is gaining or bleeding
// without opening a panel. Pure presentation.
inline std::string budget_trend_line(
    int64_t net, HudLang lang = HudLang::kEn) {
  const std::string sign = net > 0 ? "+" : "";
  return sign + format_compact(net) +
         (lang == HudLang::kVi ? "/tháng" : "/mo");
}

// Slice 8bo treasury runway: when the last month bled,
// show how many months the treasury covers at that rate
// (floor, capped 999) so a deficit reads as a deadline,
// not just a negative trend. Empty when solvent/gaining
// or already empty. Pure presentation, overflow-safe.
inline std::string budget_runway_line(
    int64_t treasury, int64_t net,
    HudLang lang = HudLang::kEn) {
  if (net >= 0 || treasury <= 0) return "";
  const uint64_t burn =
      static_cast<uint64_t>(-(net + 1)) + 1;
  uint64_t months = static_cast<uint64_t>(treasury) / burn;
  if (months > 999) months = 999;
  if (lang == HudLang::kVi)
    return " dự trữ ~" + std::to_string(months) + " tháng";
  return " runway=~" + std::to_string(months) + "mo";
}

// Slices 8bq/8br capacity fill: housing occupancy and
// jobs filled as whole percents (floor, capped 999) so
// the player sees when to build more homes/jobs without
// dividing pop/homes in their head. Empty when the
// capacity is zero. Pure presentation, overflow-safe
// for city-scale values (divide before multiply).
inline int64_t fill_percent(int64_t used, int64_t cap) {
  if (cap <= 0 || used <= 0) return 0;
  const unsigned __int128 pct =
      (static_cast<unsigned __int128>(used) * 100) /
      static_cast<unsigned __int128>(cap);
  return pct > 999 ? 999 : static_cast<int64_t>(pct);
}
inline std::string housing_fill_line(
    int64_t population, int64_t homes,
    HudLang lang = HudLang::kEn) {
  if (homes <= 0) return "";
  return (lang == HudLang::kVi ? " nhà-ở=" : " occ=") +
         std::to_string(fill_percent(population, homes)) +
         "%";
}
inline std::string jobs_fill_line(
    int64_t employed, int64_t jobs,
    HudLang lang = HudLang::kEn) {
  if (jobs <= 0) return "";
  return (lang == HudLang::kVi ? " việc-làm=" : " jobs=") +
         std::to_string(fill_percent(employed, jobs)) + "%";
}

}  // namespace astivale::sim
