// P2 follow-up: radix heap vs indexed 4-ary heap for integer
// Dijkstra keys (docs/P2_ROUTING_NEXT.md). Host-only design ranking;
// acceptance is identical distance checksum, never host timing as
// device evidence. Deterministic graph from a fixed seed.
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace {

uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15;
  x *= 0x846ca68bu; x ^= x >> 16; return x;
}

struct Graph {
  int n;
  std::vector<int> head;          // CSR offsets, size n+1
  std::vector<int> to;
  std::vector<int> w;             // integer weights 1..1000
};

Graph make_graph(int n, int deg, uint32_t seed) {
  Graph g; g.n = n; g.head.assign(n + 1, 0);
  for (int i = 0; i < n; ++i) g.head[i + 1] = g.head[i] + deg;
  g.to.resize(static_cast<size_t>(n) * deg);
  g.w.resize(g.to.size());
  for (int i = 0; i < n; ++i)
    for (int k = 0; k < deg; ++k) {
      size_t idx = static_cast<size_t>(i) * deg + k;
      uint32_t h = hash32(seed + idx * 2654435761u);
      g.to[idx] = static_cast<int>(h % static_cast<uint32_t>(n));
      g.w[idx] = 1 + static_cast<int>((h >> 8) % 1000);
    }
  return g;
}

uint64_t checksum(const std::vector<int>& dist) {
  uint64_t h = 1469598103934665603ull;
  for (int d : dist) { h ^= static_cast<uint32_t>(d); h *= 1099511628211ull; }
  return h;
}

// Indexed 4-ary heap Dijkstra (same shape as traffic_bench).
std::vector<int> dijkstra_4ary(const Graph& g, int src) {
  const int kInf = 1 << 30;
  std::vector<int> dist(g.n, kInf), pos(g.n, -1), heap;
  heap.reserve(g.n);
  auto less = [&](int a, int b) {
    return dist[a] != dist[b] ? dist[a] < dist[b] : a < b;
  };
  auto swap_at = [&](int i, int j) {
    std::swap(heap[i], heap[j]); pos[heap[i]] = i; pos[heap[j]] = j;
  };
  dist[src] = 0; pos[src] = 0; heap.push_back(src);
  while (!heap.empty()) {
    int u = heap[0];
    int last = heap.back(); heap.pop_back(); pos[u] = -2;
    if (!heap.empty()) {
      heap[0] = last; pos[last] = 0;
      int i = 0;
      for (;;) {
        int best = i;
        for (int c = 1; c <= 4; ++c) {
          int child = 4 * i + c;
          if (child < (int)heap.size() && less(heap[child], heap[best]))
            best = child;
        }
        if (best == i) break;
        swap_at(i, best); i = best;
      }
    }
    for (int e = g.head[u]; e < g.head[u + 1]; ++e) {
      int v = g.to[e], nd = dist[u] + g.w[e];
      if (nd >= dist[v]) continue;
      dist[v] = nd;
      if (pos[v] == -1) { pos[v] = (int)heap.size(); heap.push_back(v); }
      int i = pos[v];
      while (i > 0) {
        int p = (i - 1) / 4;
        if (!less(heap[i], heap[p])) break;
        swap_at(i, p); i = p;
      }
    }
  }
  return dist;
}

// Radix heap for monotone 32-bit integer keys with decrease-key by
// lazy reinsertion (stale entries skipped on pop). Tie-break by
// node id is not needed for distance correctness; checksum covers
// distances only.
struct RadixHeap {
  static constexpr int kBits = 32;
  std::vector<std::pair<uint32_t, int>> buckets[kBits + 1];
  uint32_t last = 0;
  size_t size = 0;
  static int bucket_of(uint32_t x, uint32_t last) {
    uint32_t d = x ^ last;
    return d == 0 ? 0 : 32 - __builtin_clz(d);
  }
  void push(uint32_t key, int v) {
    buckets[bucket_of(key, last)].emplace_back(key, v);
    ++size;
  }
  std::pair<uint32_t, int> pop() {
    if (buckets[0].empty()) {
      int i = 1;
      while (buckets[i].empty()) ++i;
      auto& b = buckets[i];
      uint32_t mn = UINT32_MAX;
      for (auto& kv : b) mn = std::min(mn, kv.first);
      last = mn;
      for (auto& kv : b) buckets[bucket_of(kv.first, last)].push_back(kv);
      b.clear();
    }
    auto top = buckets[0].back();
    buckets[0].pop_back();
    --size;
    return top;
  }
  bool empty() const { return size == 0; }
};

std::vector<int> dijkstra_radix(const Graph& g, int src) {
  const int kInf = 1 << 30;
  std::vector<int> dist(g.n, kInf);
  RadixHeap heap;
  dist[src] = 0;
  heap.push(0, src);
  while (!heap.empty()) {
    auto [d, u] = heap.pop();
    if (static_cast<int>(d) != dist[u]) continue;  // stale
    for (int e = g.head[u]; e < g.head[u + 1]; ++e) {
      int v = g.to[e], nd = dist[u] + g.w[e];
      if (nd < dist[v]) { dist[v] = nd; heap.push(nd, v); }
    }
  }
  return dist;
}

template <typename F>
double time_ms(F&& f, int reps) {
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < reps; ++i) f();
  auto t1 = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(t1 - t0).count() / reps;
}

}  // namespace

int main(int argc, char** argv) {
  bool quick = argc > 1 && std::strcmp(argv[1], "--quick") == 0;
  const int n = quick ? 20000 : 200000;
  const int reps = quick ? 3 : 10;
  Graph g = make_graph(n, 4, 42);
  auto d4 = dijkstra_4ary(g, 0);
  auto dr = dijkstra_radix(g, 0);
  uint64_t c4 = checksum(d4), cr = checksum(dr);
  std::printf("radix vs 4ary n=%d checksum %016llx %016llx\n", n,
              (unsigned long long)c4, (unsigned long long)cr);
  assert(c4 == cr);
  double t4 = time_ms([&] { dijkstra_4ary(g, 0); }, reps);
  double tr = time_ms([&] { dijkstra_radix(g, 0); }, reps);
  std::printf("host ms/run 4ary=%.3f radix=%.3f (ranking only)\n", t4, tr);
  return 0;
}
