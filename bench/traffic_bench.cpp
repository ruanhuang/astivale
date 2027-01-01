// Phase 0 P2 prototype: traffic assignment on a ~15k-node / ~30k-edge
// grid graph (master plan P2: 30,000 edges, <= 2 ms per shortest-path
// tree on a small core is the on-device target; host numbers here are
// only a relative baseline, never device evidence).
//
// Method: all-or-nothing assignment iterated with BPR congestion.
// Integer-only arithmetic (milliseconds, permille ratios) and flat CSR
// adjacency, matching the deterministic-sim rules; one Dijkstra tree
// per destination, then every origin's demand walks the parent chain.
// Deterministic: fixed seed, integer demand, tie-breaking by node id.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <utility>
#include <vector>

namespace {

uint64_t rng_next(uint64_t& s) {
  s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
  return s * 0x2545F4914F6CDD1DULL;
}

struct Graph {
  int w = 0, h = 0;
  std::vector<int> head;        // CSR offsets, size nodes+1
  std::vector<int> arc_to;
  std::vector<int> arc_rev;     // reverse arc index
  std::vector<int32_t> arc_free_ms;
  std::vector<int32_t> arc_capacity;  // vehicles per assignment period
  std::vector<int64_t> arc_flow;
  int nodes() const { return w * h; }
  size_t undirected_edges() const { return arc_to.size() / 2; }
};

Graph make_grid(int w, int h, uint64_t seed) {
  struct Tmp { int from, to; int32_t free_ms, cap; };
  std::vector<Tmp> tmp;
  uint64_t s = seed;
  auto add = [&](int a, int b) {
    int32_t t = 8000 + (int32_t)(rng_next(s) % 9000);   // 8..17 s/block
    int32_t cap = 600 + (int32_t)(rng_next(s) % 1200);
    tmp.push_back({a, b, t, cap});
    tmp.push_back({b, a, t, cap});
  };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      int id = y * w + x;
      if (x + 1 < w) add(id, id + 1);
      if (y + 1 < h) add(id, id + w);
    }
  Graph g; g.w = w; g.h = h;
  g.head.assign(g.nodes() + 1, 0);
  for (const auto& e : tmp) g.head[e.from + 1]++;
  for (int i = 0; i < g.nodes(); ++i) g.head[i + 1] += g.head[i];
  size_t arcs = tmp.size();
  g.arc_to.resize(arcs); g.arc_rev.resize(arcs);
  g.arc_free_ms.resize(arcs); g.arc_capacity.resize(arcs);
  g.arc_flow.assign(arcs, 0);
  std::vector<int> cursor = g.head;
  std::vector<int> index_of(arcs);
  for (size_t i = 0; i < arcs; ++i) {
    int pos = cursor[tmp[i].from]++;
    index_of[i] = pos;
    g.arc_to[pos] = tmp[i].to;
    g.arc_free_ms[pos] = tmp[i].free_ms;
    g.arc_capacity[pos] = tmp[i].cap;
  }
  // tmp arcs come in forward/reverse pairs (2k, 2k+1).
  for (size_t i = 0; i < arcs; i += 2) {
    g.arc_rev[index_of[i]] = index_of[i + 1];
    g.arc_rev[index_of[i + 1]] = index_of[i];
  }
  return g;
}

// BPR: t = t0 * (1 + 0.15*(flow/capacity)^4), integer permille math.
inline int64_t travel_ms(const Graph& g, int arc) {
  int64_t ratio = g.arc_flow[arc] * 1000 / g.arc_capacity[arc];  // permille
  if (ratio > 4000) ratio = 4000;
  int64_t r2 = ratio * ratio / 1000;          // ratio^2 * 1000
  int64_t term = 150 * (r2 * r2 / 1000) / 1000000;  // 0.15*ratio^4 permille
  return g.arc_free_ms[arc] * (1000 + term) / 1000;
}


// Price every arc once per tree (flows change only between trees).
// Returns pricing milliseconds so tree_ms can be split: at P2 size
// pricing ~60k arcs may dominate heap cost (see P2 doc).
struct TreeStats { int64_t relaxations = 0, improvements = 0; };
TreeStats g_tree_stats;  // bench-only counters, reset per assignment

double price_arcs(const Graph& g, std::vector<int32_t>& arc_time) {
  auto t0 = std::chrono::steady_clock::now();
  arc_time.resize(g.arc_to.size());
  for (size_t arc = 0; arc < g.arc_to.size(); ++arc)
    arc_time[arc] = (int32_t)travel_ms(g, (int)arc);
  auto t1 = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

// Incremental repricing: arc times depend only on arc flow, and
// flow changes only on arcs an assignment walk touches (plus the
// per-iteration reset of arcs that carried flow). Repricing just
// the dirty arcs must yield bit-identical arc_time to full
// pricing, hence identical trees/checksum; only pricing cost
// drops. Bench-only until Phase 3 fixes the query shape.
struct PricingState {
  std::vector<int32_t> arc_time;
  std::vector<char> dirty;
  std::vector<int> dirty_list;
  bool initialized = false;
  void mark_dirty(int arc) {
    if (!dirty[arc]) { dirty[arc] = 1; dirty_list.push_back(arc); }
  }
};
double price_arcs_incremental(const Graph& g, PricingState& st) {
  auto t0 = std::chrono::steady_clock::now();
  if (!st.initialized) {
    st.dirty.assign(g.arc_to.size(), 0);
    price_arcs(g, st.arc_time);
    st.initialized = true;
  } else {
    for (int arc : st.dirty_list) {
      st.arc_time[arc] = (int32_t)travel_ms(g, arc);
      st.dirty[arc] = 0;
    }
    st.dirty_list.clear();
  }
  auto t1 = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

double dijkstra(const Graph& g, int dest, std::vector<int64_t>& dist,
                std::vector<int>& parent_arc,
                std::vector<int32_t>& arc_time,
                PricingState* pricing = nullptr) {
  double pricing_ms = pricing ? price_arcs_incremental(g, *pricing)
                              : price_arcs(g, arc_time);
  const std::vector<int32_t>& times = pricing ? pricing->arc_time : arc_time;
  const int64_t kInf = (int64_t)4e14;
  dist.assign(g.nodes(), kInf);
  parent_arc.assign(g.nodes(), -1);  // arc from node toward destination
  // Indexed 4-ary heap with decrease-key: each node queued once,
  // ties broken by node id for determinism.
  std::vector<int> heap;
  std::vector<int> pos(g.nodes(), -1);
  heap.reserve(g.nodes());
  auto less = [&](int a, int b) {
    return dist[a] != dist[b] ? dist[a] < dist[b] : a < b;
  };
  auto swap_at = [&](int i, int j) {
    std::swap(heap[i], heap[j]);
    pos[heap[i]] = i;
    pos[heap[j]] = j;
  };
  auto sift_up = [&](int i) {
    while (i > 0) {
      int parent = (i - 1) / 4;
      if (!less(heap[i], heap[parent])) break;
      swap_at(i, parent);
      i = parent;
    }
  };
  dist[dest] = 0;
  heap.push_back(dest);
  pos[dest] = 0;
  while (!heap.empty()) {
    int u = heap[0];
    int last = heap.back();
    heap.pop_back();
    pos[u] = -2;  // settled
    if (!heap.empty()) {
      heap[0] = last;
      pos[last] = 0;
      int i = 0;
      for (;;) {
        int best = i;
        for (int c = 1; c <= 4; ++c) {
          int child = i * 4 + c;
          if (child < (int)heap.size() && less(heap[child], heap[best]))
            best = child;
        }
        if (best == i) break;
        swap_at(i, best);
        i = best;
      }
    }
    int64_t d = dist[u];
    for (int arc = g.head[u]; arc < g.head[u + 1]; ++arc) {
      ++g_tree_stats.relaxations;
      int v = g.arc_to[arc];
      int64_t nd = d + times[arc];
      if (nd < dist[v]) {
        ++g_tree_stats.improvements;
        dist[v] = nd;
        parent_arc[v] = g.arc_rev[arc];  // arc v -> u
        if (pos[v] == -1) {
          pos[v] = (int)heap.size();
          heap.push_back(v);
        }
        sift_up(pos[v]);
      }
    }
  }
  return pricing_ms;
}

// Radix-heap Dijkstra on the same graph/pricing. Composite 64-bit
// key (dist<<32 | node) makes extraction order identical to the
// 4-ary heap's (dist, node) order, so parent choices on ties match
// exactly and the flow checksum must be identical, not just dist.
struct RadixHeap64 {
  std::vector<uint64_t> buckets[65];
  uint64_t last = 0;
  size_t size = 0;
  static int bucket_of(uint64_t x, uint64_t last) {
    uint64_t d = x ^ last;
    return d == 0 ? 0 : 64 - __builtin_clzll(d);
  }
  void push(uint64_t key) { buckets[bucket_of(key, last)].push_back(key); ++size; }
  uint64_t pop() {
    if (buckets[0].empty()) {
      int i = 1;
      while (buckets[i].empty()) ++i;
      auto& b = buckets[i];
      uint64_t mn = UINT64_MAX;
      for (uint64_t k : b) mn = std::min(mn, k);
      last = mn;
      for (uint64_t k : b) buckets[bucket_of(k, last)].push_back(k);
      b.clear();
    }
    uint64_t top = buckets[0].back();
    buckets[0].pop_back();
    --size;
    return top;
  }
  bool empty() const { return size == 0; }
};

double dijkstra_radix(const Graph& g, int dest,
                      std::vector<int64_t>& dist,
                      std::vector<int>& parent_arc,
                      std::vector<int32_t>& arc_time,
                      PricingState* pricing = nullptr) {
  double pricing_ms = pricing ? price_arcs_incremental(g, *pricing)
                              : price_arcs(g, arc_time);
  const std::vector<int32_t>& times = pricing ? pricing->arc_time : arc_time;
  const int64_t kInf = (int64_t)4e14;
  dist.assign(g.nodes(), kInf);
  parent_arc.assign(g.nodes(), -1);
  std::vector<char> settled(g.nodes(), 0);
  RadixHeap64 heap;
  dist[dest] = 0;
  heap.push((uint64_t)(uint32_t)dest);
  while (!heap.empty()) {
    uint64_t key = heap.pop();
    int u = (int)(uint32_t)key;
    int64_t d = (int64_t)(key >> 32);
    if (d != dist[u] || settled[u]) continue;  // stale lazy entry
    settled[u] = 1;
    for (int arc = g.head[u]; arc < g.head[u + 1]; ++arc) {
      ++g_tree_stats.relaxations;
      int v = g.arc_to[arc];
      if (settled[v]) continue;
      int64_t nd = d + times[arc];
      if (nd < dist[v]) {
        ++g_tree_stats.improvements;
        dist[v] = nd;
        parent_arc[v] = g.arc_rev[arc];
        heap.push(((uint64_t)(uint32_t)nd << 32) | (uint32_t)v);
      }
    }
  }
  return pricing_ms;
}

enum class HeapKind { k4Ary, kRadix };

struct Result {
  double tree_ms = 0, assign_ms = 0, pricing_ms = 0;
  int64_t relaxations = 0, improvements = 0;
  int64_t total_flow = 0;
  uint64_t checksum = 0;
  int unreachable = 0;
};

Result run_assignment(Graph& g, int origins, int dests, int iterations,
                      uint64_t seed, HeapKind heap_kind,
                      bool incremental_pricing = false) {
  uint64_t s = seed;
  std::vector<int> dest_nodes, origin_nodes;
  std::vector<int64_t> demand;
  for (int i = 0; i < dests; ++i)
    dest_nodes.push_back((int)(rng_next(s) % g.nodes()));
  for (int i = 0; i < origins; ++i) {
    origin_nodes.push_back((int)(rng_next(s) % g.nodes()));
    demand.push_back(20 + (int64_t)(rng_next(s) % 180));
  }
  Result r;
  g_tree_stats = {};
  std::vector<int64_t> dist;
  std::vector<int> parent_arc;
  std::vector<int32_t> arc_time;
  PricingState pricing;
  for (int iter = 0; iter < iterations; ++iter) {
    if (incremental_pricing && pricing.initialized) {
      for (size_t arc = 0; arc < g.arc_flow.size(); ++arc)
        if (g.arc_flow[arc] != 0) pricing.mark_dirty((int)arc);
    }
    std::fill(g.arc_flow.begin(), g.arc_flow.end(), 0);
    for (int d = 0; d < dests; ++d) {
      auto t0 = std::chrono::steady_clock::now();
      PricingState* pp = incremental_pricing ? &pricing : nullptr;
      r.pricing_ms += heap_kind == HeapKind::kRadix
          ? dijkstra_radix(g, dest_nodes[d], dist, parent_arc, arc_time, pp)
          : dijkstra(g, dest_nodes[d], dist, parent_arc, arc_time, pp);
      auto t1 = std::chrono::steady_clock::now();
      r.tree_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
      for (int o = 0; o < origins; ++o) {
        if (o % dests != d) continue;
        int node = origin_nodes[o];
        if (parent_arc[node] < 0 && node != dest_nodes[d]) {
          ++r.unreachable;
          continue;
        }
        r.total_flow += demand[o];
        int guard = 0;
        while (node != dest_nodes[d] && guard++ < g.nodes()) {
          int arc = parent_arc[node];
          g.arc_flow[arc] += demand[o];
          if (incremental_pricing) pricing.mark_dirty(arc);
          node = g.arc_to[arc];
        }
      }
      auto t2 = std::chrono::steady_clock::now();
      r.assign_ms += std::chrono::duration<double, std::milli>(t2 - t1).count();
    }
  }
  uint64_t h = 1469598103934665603ULL;
  for (int64_t f : g.arc_flow) {
    h ^= (uint64_t)f + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
  }
  r.checksum = h;
  r.tree_ms /= (iterations * dests);
  r.pricing_ms /= (iterations * dests);
  r.relaxations = g_tree_stats.relaxations / (iterations * dests);
  r.improvements = g_tree_stats.improvements / (iterations * dests);
  r.assign_ms /= iterations;
  return r;
}

}  // namespace

int main(int argc, char** argv) {
  bool quick = argc > 1 && std::strcmp(argv[1], "--quick") == 0;
  int w = quick ? 30 : 122, h = quick ? 30 : 123;
  int origins = quick ? 64 : 1024, dests = quick ? 4 : 16;
  int iterations = quick ? 2 : 5;
  Graph g = make_grid(w, h, 0xA5717A1EULL);
  std::printf("nodes=%d undirected_edges=%zu origins=%d dests=%d iters=%d\n",
              g.nodes(), g.undirected_edges(), origins, dests, iterations);
  Result r1 = run_assignment(g, origins, dests, iterations, 12345,
                             HeapKind::k4Ary);
  Graph g2 = make_grid(w, h, 0xA5717A1EULL);
  Result r2 = run_assignment(g2, origins, dests, iterations, 12345,
                             HeapKind::kRadix);
  std::printf("tree_ms_avg=%.3f pricing_ms_avg=%.3f assign_ms_per_iter=%.3f total_flow=%lld "
              "unreachable=%d checksum=%016llx\n",
              r1.tree_ms, r1.pricing_ms, r1.assign_ms,
              (long long)r1.total_flow,
              r1.unreachable, (unsigned long long)r1.checksum);
  if (r1.unreachable != 0) { std::printf("FAIL unreachable\n"); return 1; }
  std::printf("relaxations/tree=%lld improvements/tree=%lld\n",
              (long long)r1.relaxations, (long long)r1.improvements);
  std::printf("radix tree_ms_avg=%.3f pricing_ms_avg=%.3f checksum=%016llx total_flow=%lld\n",
              r2.tree_ms, r2.pricing_ms, (unsigned long long)r2.checksum,
              (long long)r2.total_flow);
  if (r1.relaxations != r2.relaxations ||
      r1.improvements != r2.improvements) {
    std::printf("FAIL radix counter mismatch\n"); return 1;
  }
  if (r1.checksum != r2.checksum || r1.total_flow != r2.total_flow) {
    std::printf("FAIL radix checksum mismatch\n"); return 1;
  }
  Graph g3 = make_grid(w, h, 0xA5717A1EULL);
  Result r3 = run_assignment(g3, origins, dests, iterations, 12345,
                             HeapKind::k4Ary, true);
  std::printf("incremental-pricing tree_ms_avg=%.3f pricing_ms_avg=%.3f checksum=%016llx total_flow=%lld\n",
              r3.tree_ms, r3.pricing_ms, (unsigned long long)r3.checksum,
              (long long)r3.total_flow);
  if (r1.checksum != r3.checksum || r1.total_flow != r3.total_flow ||
      r1.relaxations != r3.relaxations ||
      r1.improvements != r3.improvements) {
    std::printf("FAIL incremental pricing mismatch\n"); return 1;
  }
  std::printf("P2 BENCH OK (host only; A55 target <=2 ms/tree unverified)\n");
  return 0;
}
