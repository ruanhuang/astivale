// Phase 0 P2 prototype: traffic assignment on a ~15k-node / ~30k-edge
// grid graph (master plan P2: 30,000 edges, <= 2 ms per shortest-path
// tree on a small core is the on-device target; host numbers here are
// only a relative baseline, never device evidence).
//
// Method: all-or-nothing assignment iterated with BPR congestion
// (t = t0 * (1 + 0.15*(flow/capacity)^4)). One Dijkstra tree per
// destination, then every origin's demand walks the parent chain.
// Deterministic: fixed seed, integer demand, tie-breaking by node id.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <queue>
#include <utility>
#include <vector>

namespace {

uint64_t rng_next(uint64_t& s) {
  s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
  return s * 0x2545F4914F6CDD1DULL;
}

struct Edge {
  int to;
  int rev;          // index of the reverse arc in edges[rev_from]
  int rev_from;
  double free_time; // seconds
  double capacity;  // vehicles per assignment period
  double flow = 0.0;
};

struct Graph {
  int w = 0, h = 0;
  std::vector<std::vector<Edge>> adj;
  int nodes() const { return w * h; }
  size_t undirected_edges() const {
    size_t arcs = 0;
    for (const auto& a : adj) arcs += a.size();
    return arcs / 2;
  }
};

Graph make_grid(int w, int h, uint64_t seed) {
  Graph g; g.w = w; g.h = h; g.adj.resize(w * h);
  uint64_t s = seed;
  auto add = [&](int a, int b) {
    double t = 8.0 + (rng_next(s) % 900) / 100.0;      // 8..17 s per block
    double cap = 600.0 + (rng_next(s) % 1200);          // veh/period
    int ia = (int)g.adj[a].size(), ib = (int)g.adj[b].size();
    g.adj[a].push_back({b, ib, b, t, cap, 0.0});
    g.adj[b].push_back({a, ia, a, t, cap, 0.0});
  };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      int id = y * w + x;
      if (x + 1 < w) add(id, id + 1);
      if (y + 1 < h) add(id, id + w);
    }
  return g;
}

double travel_time(const Edge& e) {
  double ratio = e.flow / e.capacity;
  double r2 = ratio * ratio;
  return e.free_time * (1.0 + 0.15 * r2 * r2);
}

// Dijkstra from destination; fills parent node/arc for flow loading.
void dijkstra(const Graph& g, int dest, std::vector<double>& dist,
              std::vector<int>& parent_node, std::vector<int>& parent_arc) {
  const double kInf = 1e100;
  dist.assign(g.nodes(), kInf);
  parent_node.assign(g.nodes(), -1);
  parent_arc.assign(g.nodes(), -1);
  using Item = std::pair<double, int>;  // (dist, node): id breaks ties
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
  dist[dest] = 0.0;
  pq.emplace(0.0, dest);
  while (!pq.empty()) {
    auto [d, u] = pq.top(); pq.pop();
    if (d > dist[u]) continue;
    for (int i = 0; i < (int)g.adj[u].size(); ++i) {
      const Edge& e = g.adj[u][i];
      double nd = d + travel_time(e);
      if (nd < dist[e.to] - 1e-12) {
        dist[e.to] = nd;
        parent_node[e.to] = u;
        parent_arc[e.to] = e.rev;  // arc index in adj[u] pointing back
        pq.emplace(nd, e.to);
      }
    }
  }
}

struct Result {
  double tree_ms = 0, assign_ms = 0, total_flow = 0;
  uint64_t checksum = 0;
  int unreachable = 0;
};

Result run_assignment(Graph& g, int origins, int dests, int iterations,
                      uint64_t seed) {
  uint64_t s = seed;
  std::vector<int> dest_nodes, origin_nodes;
  std::vector<double> demand;
  for (int i = 0; i < dests; ++i)
    dest_nodes.push_back((int)(rng_next(s) % g.nodes()));
  for (int i = 0; i < origins; ++i) {
    origin_nodes.push_back((int)(rng_next(s) % g.nodes()));
    demand.push_back(20.0 + (rng_next(s) % 180));
  }
  Result r;
  std::vector<double> dist;
  std::vector<int> parent_node, parent_arc;
  for (int iter = 0; iter < iterations; ++iter) {
    for (auto& a : g.adj) for (auto& e : a) e.flow = 0.0;
    for (int d = 0; d < dests; ++d) {
      auto t0 = std::chrono::steady_clock::now();
      dijkstra(g, dest_nodes[d], dist, parent_node, parent_arc);
      auto t1 = std::chrono::steady_clock::now();
      r.tree_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
      for (int o = 0; o < origins; ++o) {
        if (o % dests != d) continue;
        int node = origin_nodes[o];
        if (parent_node[node] < 0 && node != dest_nodes[d]) {
          ++r.unreachable;
          continue;
        }
        double flow = demand[o];
        r.total_flow += flow;
        int guard = 0;
        while (node != dest_nodes[d] && guard++ < g.nodes()) {
          int next = parent_node[node];
          // Arc node->next: find via parent_arc recorded from next side.
          int arc = -1;
          for (int i = 0; i < (int)g.adj[node].size(); ++i)
            if (g.adj[node][i].to == next) { arc = i; break; }
          if (arc < 0) { ++r.unreachable; break; }
          g.adj[node][arc].flow += flow;
          node = next;
        }
      }
      auto t2 = std::chrono::steady_clock::now();
      r.assign_ms += std::chrono::duration<double, std::milli>(t2 - t1).count();
    }
  }
  // Deterministic checksum over final flows (quantized to 0.001).
  uint64_t h = 1469598103934665603ULL;
  for (const auto& a : g.adj)
    for (const auto& e : a) {
      uint64_t q = (uint64_t)std::llround(e.flow * 1000.0);
      h ^= q + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    }
  r.checksum = h;
  r.tree_ms /= (iterations * dests);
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
  Result r1 = run_assignment(g, origins, dests, iterations, 12345);
  Graph g2 = make_grid(w, h, 0xA5717A1EULL);
  Result r2 = run_assignment(g2, origins, dests, iterations, 12345);
  std::printf("tree_ms_avg=%.3f assign_ms_per_iter=%.3f total_flow=%.0f "
              "unreachable=%d checksum=%016llx\n",
              r1.tree_ms, r1.assign_ms, r1.total_flow, r1.unreachable,
              (unsigned long long)r1.checksum);
  if (r1.unreachable != 0) { std::printf("FAIL unreachable\n"); return 1; }
  if (r1.checksum != r2.checksum) { std::printf("FAIL nondeterministic\n"); return 1; }
  std::printf("P2 BENCH OK (host only; A55 target <=2 ms/tree unverified)\n");
  return 0;
}
