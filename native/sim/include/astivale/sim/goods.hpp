#pragma once
// ADR 0017 slice 1: pure goods-supply core. One aggregate
// goods stock per district (plan 13.2 narrow precursor):
// local employed produce, residents consume, unmet demand
// is a readable shortage. Integer only, deterministic, no
// state; the stock column + snapshot are slice 2, utility
// wiring slice 3. All constants [GT] placeholders.
#include <cstdint>

namespace astivale::sim {

// Goods produced per local employed worker per month, in
// milli-units [GT]; goods demanded per resident per month,
// milli-units [GT]. Production above demand at full
// employment (600 per mille participation) so a balanced
// district runs a surplus: 0.6 * 2000 = 1200 >= 1000.
inline constexpr int64_t kGoodsOutputPerWorkerMilli = 2000;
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

}  // namespace astivale::sim
