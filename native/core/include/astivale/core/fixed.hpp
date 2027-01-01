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

}  // namespace astivale::core
