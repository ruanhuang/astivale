#pragma once
// ADR 0017 slice 1: pure goods-supply core. One aggregate
// goods stock per district (plan 13.2 narrow precursor):
// local employed produce, residents consume, unmet demand
// is a readable shortage. Integer only, deterministic, no
// state; the stock column + snapshot are slice 2, utility
// wiring slice 3, inter-district trade slice 4. All
// constants [GT] placeholders.
#include <algorithm>
#include <cstdint>
#include <vector>

namespace astivale::sim {

// Goods produced per local employed worker per month, in
// milli-units [GT]; goods demanded per resident per month,
// milli-units [GT]. Slice 7c recalibration: output was
// 2000, balancing at 500 employed per mille residents --
// but age-band participation (ADR 0005) makes eligible
// workers only ~500 per mille in a mature district
// (slice 7a: 498/506 citywide at 5836 pop), so goods
// balance was structurally unreachable and food stayed
// halved. 2400 balances at 417 employed per mille and
// runs a surplus at full eligible employment:
// 0.5 * 2400 = 1200 >= 1000.
inline constexpr int64_t kGoodsOutputPerWorkerMilli = 2400;
inline constexpr int64_t kGoodsDemandPerResidentMilli = 1000;
// Stock cap so a jobs-only district cannot hoard forever
// (spoilage/warehouse limit abstraction) [GT].
inline constexpr int64_t kGoodsStockCap = int64_t{4'000'000'000LL};

inline int64_t goods_produced_milli(int64_t employed_local) {
  if (employed_local <= 0) return 0;
  __int128 v = static_cast<__int128>(employed_local) *
               kGoodsOutputPerWorkerMilli;
  return v > kGoodsStockCap ? kGoodsStockCap
                            : static_cast<int64_t>(v);
}
inline int64_t goods_demand_milli(int64_t residents) {
  if (residents <= 0) return 0;
  __int128 v = static_cast<__int128>(residents) *
               kGoodsDemandPerResidentMilli;
  return v > kGoodsStockCap ? kGoodsStockCap
                            : static_cast<int64_t>(v);
}

// Cover shortage: share of one month's demand the current
// stock cannot cover [0,1000]; 0 with no demand. Derived
// reading for summary/utility (ADR 0017 slices 2-3).
inline int64_t goods_cover_shortage_milli(int64_t stock,
                                          int64_t residents) {
  const int64_t demand = goods_demand_milli(residents);
  if (demand <= 0 || stock >= demand) return 0;
  const int64_t s = stock < 0 ? 0 : stock;
  return static_cast<int64_t>(
      static_cast<__int128>(demand - s) * 1000 / demand);
}
// Food need after goods shortage (ADR 0017 slice 3): full
// shortage halves the delivered food need [GT], no shortage
// leaves it; hostile inputs clamp.
inline int64_t food_need_with_goods_milli(int64_t food_milli,
                                          int64_t shortage_milli) {
  const int64_t f = food_milli < 0 ? 0
                    : (food_milli > 1000 ? 1000 : food_milli);
  const int64_t sh = shortage_milli < 0 ? 0
                     : (shortage_milli > 1000 ? 1000
                                              : shortage_milli);
  return f * (1000 - sh / 2) / 1000;
}

struct GoodsMonth {
  int64_t stock_after = 0;
  int64_t consumed = 0;
  int64_t unmet = 0;
  // Unmet share of demand in milli [0, 1000]; 0 when
  // there is no demand (empty district is not "short").
  int64_t shortage_milli = 0;
};

// Exact inventory accounting (plan I5):
// stock_after = min(cap, stock + produced - consumed),
// consumed = min(demand, stock + produced),
// unmet = demand - consumed. Hostile negatives clamp to
// 0; overflow-safe via __int128 + cap.
inline GoodsMonth goods_month(int64_t stock, int64_t produced,
                              int64_t demand) {
  const int64_t s = stock < 0 ? 0 : stock;
  const int64_t p = produced < 0 ? 0 : produced;
  const int64_t d = demand < 0 ? 0 : demand;
  __int128 available = static_cast<__int128>(s) + p;
  GoodsMonth out;
  out.consumed = available >= d ? d
                                : static_cast<int64_t>(available);
  out.unmet = d - out.consumed;
  __int128 after = available - out.consumed;
  out.stock_after = after > kGoodsStockCap
                        ? kGoodsStockCap
                        : static_cast<int64_t>(after);
  out.shortage_milli =
      d > 0 ? static_cast<int64_t>(
                  static_cast<__int128>(out.unmet) * 1000 / d)
            : 0;
  return out;
}

// ADR 0017 slice 4: inter-district trade. Each district
// keeps a one-month demand reserve; stock above reserve is
// surplus, stock below one month's demand is need. Pairs
// ship nearest-first (Manhattan cells, then recipient id,
// then donor id) so allocation is deterministic and local
// supply is used before distant supply. Exact conservation:
// total stock after == total before (hostile stocks clamp
// to [0, cap] first); a donor never drops below reserve and
// a recipient never rises above one month's demand. Freight
// congestion is a later slice; no prices/imports yet.
struct GoodsTradeNode {
  int32_t district = 0;
  int64_t stock = 0;
  int64_t residents = 0;
  int32_t grid_x = 0;
  int32_t grid_y = 0;
};
struct GoodsTradeFlow {
  int32_t from_district = 0;
  int32_t to_district = 0;
  int64_t shipped_milli = 0;
  int64_t distance = 0;
};
struct GoodsTradeResult {
  bool applied = false;
  std::vector<int64_t> stock_after;  // aligned to input
  std::vector<GoodsTradeFlow> flows;
  int64_t shipped_milli = 0;
};
inline GoodsTradeResult goods_trade_month(
    const std::vector<GoodsTradeNode>& nodes) {
  GoodsTradeResult out;
  out.stock_after.reserve(nodes.size());
  std::vector<int64_t> surplus(nodes.size(), 0);
  std::vector<int64_t> need(nodes.size(), 0);
  for (size_t i = 0; i < nodes.size(); ++i) {
    int64_t stock = nodes[i].stock < 0 ? 0 : nodes[i].stock;
    if (stock > kGoodsStockCap) stock = kGoodsStockCap;
    out.stock_after.push_back(stock);
    const int64_t demand = goods_demand_milli(nodes[i].residents);
    if (stock > demand) surplus[i] = stock - demand;
    if (stock < demand) need[i] = demand - stock;
  }
  struct Pair { int64_t distance; size_t donor; size_t recip; };
  std::vector<Pair> pairs;
  for (size_t d = 0; d < nodes.size(); ++d) {
    if (surplus[d] <= 0) continue;
    for (size_t r = 0; r < nodes.size(); ++r) {
      if (r == d || need[r] <= 0) continue;
      const int64_t dx = static_cast<int64_t>(nodes[d].grid_x) -
                         nodes[r].grid_x;
      const int64_t dy = static_cast<int64_t>(nodes[d].grid_y) -
                         nodes[r].grid_y;
      pairs.push_back({(dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy),
                       d, r});
    }
  }
  std::sort(pairs.begin(), pairs.end(),
            [&](const Pair& a, const Pair& b) {
              if (a.distance != b.distance)
                return a.distance < b.distance;
              if (nodes[a.recip].district !=
                  nodes[b.recip].district)
                return nodes[a.recip].district <
                       nodes[b.recip].district;
              return nodes[a.donor].district <
                     nodes[b.donor].district;
            });
  for (const Pair& pair : pairs) {
    const int64_t ship = surplus[pair.donor] < need[pair.recip]
                             ? surplus[pair.donor]
                             : need[pair.recip];
    if (ship <= 0) continue;
    surplus[pair.donor] -= ship;
    need[pair.recip] -= ship;
    out.stock_after[pair.donor] -= ship;
    out.stock_after[pair.recip] += ship;
    out.shipped_milli += ship;
    out.flows.push_back({nodes[pair.donor].district,
                         nodes[pair.recip].district, ship,
                         pair.distance});
  }
  out.applied = true;
  return out;
}

}  // namespace astivale::sim
