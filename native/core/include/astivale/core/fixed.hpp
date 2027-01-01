#pragma once
#include <cstdint>

namespace astivale::core {

// Q32.32 fixed-point: deterministic across x64/arm64, no float in sim.
struct Fixed {
  int64_t raw = 0;
  static constexpr int kFracBits = 32;
  static constexpr Fixed from_int(int64_t v) { return {v << kFracBits}; }
  static constexpr Fixed from_raw(int64_t r) { return {r}; }
  constexpr int64_t to_int() const { return raw >> kFracBits; }
  constexpr Fixed operator+(Fixed o) const { return {raw + o.raw}; }
  constexpr Fixed operator-(Fixed o) const { return {raw - o.raw}; }
  constexpr Fixed operator*(Fixed o) const {
    __int128 p = static_cast<__int128>(raw) * o.raw;
    return {static_cast<int64_t>(p >> kFracBits)};
  }
  constexpr bool operator==(Fixed o) const { return raw == o.raw; }
  constexpr bool operator<(Fixed o) const { return raw < o.raw; }
};

// Counter-based RNG (splitmix64): deterministic, order-independent.
constexpr uint64_t rng_next(uint64_t seed, uint64_t counter) {
  uint64_t z = seed + 0x9E3779B97F4A7C15ull * (counter + 1);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}

// FNV-1a 64 state hash.
constexpr uint64_t hash_mix(uint64_t h, uint64_t v) {
  for (int i = 0; i < 8; ++i) {
    h ^= (v >> (i * 8)) & 0xFFull;
    h *= 0x100000001B3ull;
  }
  return h;
}
inline constexpr uint64_t kHashSeed = 0xCBF29CE484222325ull;

// Logistic(x) = 1/(1+exp(-x)) via fixed-point LUT (plan 11.4:
// exp/logistic from tables, never libm, so migration is bit-
// identical on x64/arm64). Table: x = -8..8 step 0.25, Q32.32,
// linear interpolation between entries; outside [-8, 8] clamps
// to the end values (logistic(-8) ~ 0.000335, never exactly 0/1,
// so migration pressure never fully vanishes or saturates).
// Monotonic non-decreasing; logistic(0) == 0.5 exactly.
inline Fixed logistic_fixed(Fixed x) {
  static constexpr int64_t kTable[65] = {
      1440318LL, 1849229LL, 2374166LL, 3048011LL,
      3912935LL, 5023008LL, 6447529LL, 8275262LL,
      10619836LL, 13626569LL, 17481108LL, 22420269LL,
      28745576LL, 36840019LL, 47188559LL, 60402818LL,
      77250184LL, 98687052LL, 125895072LL, 160317760LL,
      203692574LL, 258070197LL, 325808402LL, 409522833LL,
      511972652LL, 635857874LL, 783511659LL, 956489813LL,
      1155094609LL, 1377916995LL, 1621524825LL, 1880437610LL,
      2147483648LL, 2414529686LL, 2673442471LL, 2917050301LL,
      3139872687LL, 3338477483LL, 3511455637LL, 3659109422LL,
      3782994644LL, 3885444463LL, 3969158894LL, 4036897099LL,
      4091274722LL, 4134649536LL, 4169072224LL, 4196280244LL,
      4217717112LL, 4234564478LL, 4247778737LL, 4258127277LL,
      4266221720LL, 4272547027LL, 4277486188LL, 4281340727LL,
      4284347460LL, 4286692034LL, 4288519767LL, 4289944288LL,
      4291054361LL, 4291919285LL, 4292593130LL, 4293118067LL,
      4293526978LL,
  };
  const int64_t lo = -8LL << Fixed::kFracBits;
  const int64_t hi = 8LL << Fixed::kFracBits;
  int64_t raw = x.raw < lo ? lo : (x.raw > hi ? hi : x.raw);
  // Position in table units of 0.25: (raw - lo) / 2^30, 0..64.
  const uint64_t pos = static_cast<uint64_t>(raw - lo);
  const size_t idx = static_cast<size_t>(pos >> 30);
  if (idx >= 64) return Fixed::from_raw(kTable[64]);
  const uint64_t frac = pos & ((1ull << 30) - 1);  // of 0.25 step
  const __int128 delta = static_cast<__int128>(kTable[idx + 1]) - kTable[idx];
  const int64_t interp = kTable[idx] +
      static_cast<int64_t>(delta * static_cast<__int128>(frac) >> 30);
  return Fixed::from_raw(interp);
}

}  // namespace astivale::core
