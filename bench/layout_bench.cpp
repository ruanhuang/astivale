// Phase 0 P1 prototype (host part): AoS vs SoA vs AoSoA layout for
// entity tables. Master plan P1 wants the decision from >= 3 real
// devices; host numbers only check the harness and relative shape.
// Kernels: (1) scan few fields (age/flags) over all entities,
// (2) update positions of active entities. Checksums must match
// across layouts for identical input.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
uint64_t rng_next(uint64_t& s) {
  s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
  return s * 0x2545F4914F6CDD1DULL;
}
double now_ms() {
  return std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Entity {  // AoS: 32 bytes
  int32_t x, y, vx, vy;
  uint32_t home, work;
  uint16_t age;
  uint16_t flags;
  uint32_t pad;
};

struct Soa {
  std::vector<int32_t> x, y, vx, vy;
  std::vector<uint32_t> home, work;
  std::vector<uint16_t> age, flags;
};

constexpr int kBlock = 16;  // AoSoA block: one field array per block
struct Block {
  int32_t x[kBlock], y[kBlock], vx[kBlock], vy[kBlock];
  uint32_t home[kBlock], work[kBlock];
  uint16_t age[kBlock], flags[kBlock];
};

uint64_t scan_aos(const std::vector<Entity>& v) {
  uint64_t sum = 0;
  for (const auto& e : v) if (e.flags & 1) sum += e.age + (e.flags >> 1);
  return sum;
}
uint64_t scan_soa(const Soa& s) {
  uint64_t sum = 0;
  for (size_t i = 0; i < s.age.size(); ++i)
    if (s.flags[i] & 1) sum += s.age[i] + (s.flags[i] >> 1);
  return sum;
}
uint64_t scan_aosoa(const std::vector<Block>& v, size_t n) {
  uint64_t sum = 0;
  size_t done = 0;
  for (const auto& b : v) {
    size_t take = n - done < (size_t)kBlock ? n - done : (size_t)kBlock;
    for (size_t i = 0; i < take; ++i)
      if (b.flags[i] & 1) sum += b.age[i] + (b.flags[i] >> 1);
    done += take;
  }
  return sum;
}
uint64_t update_aos(std::vector<Entity>& v) {
  uint64_t sum = 0;
  for (auto& e : v) if (e.flags & 1) { e.x += e.vx; e.y += e.vy; sum += (uint32_t)e.x; }
  return sum;
}
uint64_t update_soa(Soa& s) {
  uint64_t sum = 0;
  for (size_t i = 0; i < s.x.size(); ++i)
    if (s.flags[i] & 1) { s.x[i] += s.vx[i]; s.y[i] += s.vy[i]; sum += (uint32_t)s.x[i]; }
  return sum;
}
uint64_t update_aosoa(std::vector<Block>& v, size_t n) {
  uint64_t sum = 0;
  size_t done = 0;
  for (auto& b : v) {
    size_t take = n - done < (size_t)kBlock ? n - done : (size_t)kBlock;
    for (size_t i = 0; i < take; ++i)
      if (b.flags[i] & 1) { b.x[i] += b.vx[i]; b.y[i] += b.vy[i]; sum += (uint32_t)b.x[i]; }
    done += take;
  }
  return sum;
}

template <typename F>
double bench(F&& f, int reps, uint64_t& out) {
  double best = 1e100;
  for (int r = 0; r < reps; ++r) {
    double t0 = now_ms();
    out = f();
    double dt = now_ms() - t0;
    if (dt < best) best = dt;
  }
  return best;
}
}  // namespace

int main(int argc, char** argv) {
  bool quick = argc > 1 && std::strcmp(argv[1], "--quick") == 0;
  const size_t n = quick ? 50000 : 1000000;
  const int reps = quick ? 3 : 10;
  std::vector<Entity> aos(n);
  Soa soa;
  soa.x.resize(n); soa.y.resize(n); soa.vx.resize(n); soa.vy.resize(n);
  soa.home.resize(n); soa.work.resize(n); soa.age.resize(n); soa.flags.resize(n);
  std::vector<Block> aosoa((n + kBlock - 1) / kBlock);
  uint64_t s = 0xA5717A1EULL;
  for (size_t i = 0; i < n; ++i) {
    Entity e;
    e.x = (int32_t)rng_next(s); e.y = (int32_t)rng_next(s);
    e.vx = (int32_t)(rng_next(s) % 21) - 10;
    e.vy = (int32_t)(rng_next(s) % 21) - 10;
    e.home = (uint32_t)rng_next(s); e.work = (uint32_t)rng_next(s);
    e.age = (uint16_t)(rng_next(s) % 100);
    e.flags = (uint16_t)rng_next(s);
    e.pad = 0;
    aos[i] = e;
    soa.x[i] = e.x; soa.y[i] = e.y; soa.vx[i] = e.vx; soa.vy[i] = e.vy;
    soa.home[i] = e.home; soa.work[i] = e.work;
    soa.age[i] = e.age; soa.flags[i] = e.flags;
    Block& b = aosoa[i / kBlock];
    size_t j = i % kBlock;
    b.x[j] = e.x; b.y[j] = e.y; b.vx[j] = e.vx; b.vy[j] = e.vy;
    b.home[j] = e.home; b.work[j] = e.work; b.age[j] = e.age; b.flags[j] = e.flags;
  }
  uint64_t c1, c2, c3;
  double t_scan_aos = bench([&] { return scan_aos(aos); }, reps, c1);
  double t_scan_soa = bench([&] { return scan_soa(soa); }, reps, c2);
  double t_scan_aosoa = bench([&] { return scan_aosoa(aosoa, n); }, reps, c3);
  std::printf("n=%zu scan_ms aos=%.3f soa=%.3f aosoa=%.3f checksum=%llu\n",
              n, t_scan_aos, t_scan_soa, t_scan_aosoa,
              (unsigned long long)c1);
  if (c1 != c2 || c1 != c3) { std::printf("FAIL scan checksum\n"); return 1; }
  // Update kernels mutate; run each layout the same number of reps and
  // compare final checksums from a single extra pass each.
  uint64_t u1, u2, u3;
  double t_up_aos = bench([&] { return update_aos(aos); }, reps, u1);
  double t_up_soa = bench([&] { return update_soa(soa); }, reps, u2);
  double t_up_aosoa = bench([&] { return update_aosoa(aosoa, n); }, reps, u3);
  std::printf("update_ms aos=%.3f soa=%.3f aosoa=%.3f\n",
              t_up_aos, t_up_soa, t_up_aosoa);
  if (u1 != u2 || u1 != u3) { std::printf("FAIL update checksum\n"); return 1; }
  std::printf("P1 BENCH OK (host only; layout decision needs real devices)\n");
  return 0;
}
