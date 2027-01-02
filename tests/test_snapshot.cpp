// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "astivale/sim/snapshot.hpp"
using namespace astivale::sim;
int main() {
  Sim sim(42);
  sim.enqueue({1, CommandType::kBuildHomes, 1000});
  sim.enqueue({1, CommandType::kAddResidents, 500});
  sim.enqueue({1, CommandType::kAddJobs, 200});
  sim.enqueue({1, CommandType::kAddFoodCapacity, 600});
  sim.enqueue({1, CommandType::kAddHealthCapacity, 300});
  sim.enqueue({1, CommandType::kAddEducationCapacity, 150});
  for (int i = 0; i < 10000; ++i) sim.tick();
  Snapshot snap = snapshot_of(sim, 42);
  auto bytes = encode_snapshot(snap);
  assert(bytes.size() > 136 && bytes[4] == 20);  // v17 + payloads
  assert(snap.treasury == sim.treasury() &&
         snap.income_tax_per_mille == 100 &&
         snap.property_tax_milli_per_home == 1000);
  Snapshot back;
  assert(decode_snapshot(bytes.data(), bytes.size(), &back));
  assert(back.tick == 10000 && back.homes == 1000 && back.jobs == 200);
  assert(back.districts.power_capacity[0] == 0 &&
         back.districts.water_capacity[0] == 0);
  // At tick 10000 (2 monthly advances) health (6 mo) and
  // education (3 mo) are still under construction (ADR
  // 0008): landed 100/100, queued 200/50.
  assert(back.services.food_capacity == 600 &&
         back.services.health_capacity == 100 &&
         back.services.education_capacity == 100);
  assert(back.construction.rows.size() == 2 &&
         back.construction.queued_units() == 250);
  assert(back.population == sim.population());
  assert(back.state_hash == sim.state_hash());
  // Any single-byte corruption in payload/hash must fail closed.
  for (size_t i = 8; i < bytes.size(); ++i) {
    auto bad = bytes;
    bad[i] ^= 0xFF;
    Snapshot out;
    out.seed = 1; out.tick = 2;
    assert(!decode_snapshot(bad.data(), bad.size(), &out));
    assert(out.seed == 1 && out.tick == 2);
  }
  assert(!decode_snapshot(bytes.data(), bytes.size() - 1, &back));
  // Restore + continue must match the original continuing, including
  // a future command enqueued on both.
  assert(back.cohorts.state_hash() == sim.cohorts().state_hash());
  assert(back.districts.size() == 1 &&
         back.districts.homes[0] == 1000 &&
         back.districts.jobs[0] == 200);
  Sim restored = Sim::restore(back.seed, back.tick, back.cohorts,
                              back.districts, back.treasury,
                              back.income_tax_per_mille,
                              back.property_tax_milli_per_home,
                              back.construction, back.zoning, back.placement);
  assert(restored.state_hash() == sim.state_hash());
  sim.enqueue({20000, CommandType::kAddResidents, 100});
  restored.enqueue({20000, CommandType::kAddResidents, 100});
  for (int i = 0; i < 50000; ++i) { sim.tick(); restored.tick(); }
  assert(restored.state_hash() == sim.state_hash());
  assert(restored.population() == sim.population());
  assert(restored.treasury() == sim.treasury());

  // v16 migration fixture: AVCQ v1 + AVZN, no AVPL;
  // placement migrates empty after the v16 hash verifies.
  {
    uint32_t cc16 = 0;
    for (int i = 3; i >= 0; --i)
      cc16 = (cc16 << 8) | bytes[136 + 8 + i];
    const size_t clen16 = 16 + static_cast<size_t>(cc16) * 36 + 8;
    std::vector<uint8_t> v16(bytes.begin(), bytes.begin() + 136);
    v16.insert(v16.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen16);
    auto dt16 = encode_district_snapshot(snap.districts);
    v16.insert(v16.end(), dt16.begin(), dt16.end());
    auto q16 = encode_construction_snapshot_v1(snap.construction);
    v16.insert(v16.end(), q16.begin(), q16.end());
    auto z16 = encode_zoning_snapshot(snap.zoning);
    v16.insert(v16.end(), z16.begin(), z16.end());
    const uint64_t h16 = snapshot_hash_v16(snap);
    for (int i = 0; i < 8; ++i)
      v16[128 + i] = static_cast<uint8_t>(h16 >> (8 * i));
    v16[4] = 16;
    Snapshot mig16;
    assert(decode_snapshot(v16.data(), v16.size(), &mig16));
    assert(mig16.placement.district_count() == 0 &&
           mig16.placement.total_reserved() == 0);
    assert(mig16.state_hash == snapshot_hash(mig16));
    v16[128] ^= 0xFF;
    assert(!decode_snapshot(v16.data(), v16.size(), &mig16));
  }
  // v17 migration fixture: AVCQ v2 + AVPL, no AVPB;
  // registry migrates empty after the v17 hash verifies.
  {
    uint32_t cc17 = 0;
    for (int i = 3; i >= 0; --i)
      cc17 = (cc17 << 8) | bytes[136 + 8 + i];
    const size_t clen17 = 16 + static_cast<size_t>(cc17) * 36 + 8;
    std::vector<uint8_t> v17(bytes.begin(), bytes.begin() + 136);
    v17.insert(v17.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen17);
    auto dt17 = encode_district_snapshot(snap.districts);
    v17.insert(v17.end(), dt17.begin(), dt17.end());
    auto q17 = encode_construction_snapshot_v2(snap.construction);
    v17.insert(v17.end(), q17.begin(), q17.end());
    auto z17 = encode_zoning_snapshot(snap.zoning);
    v17.insert(v17.end(), z17.begin(), z17.end());
    auto p17 = encode_placement(snap.placement);
    v17.insert(v17.end(), p17.begin(), p17.end());
    const uint64_t h17 = snapshot_hash_v17(snap);
    for (int i = 0; i < 8; ++i)
      v17[128 + i] = static_cast<uint8_t>(h17 >> (8 * i));
    v17[4] = 17;
    Snapshot mig17;
    assert(decode_snapshot(v17.data(), v17.size(), &mig17));
    assert(mig17.registry.empty());
    assert(mig17.state_hash == snapshot_hash(mig17));
    v17[128] ^= 0xFF;
    assert(!decode_snapshot(v17.data(), v17.size(), &mig17));
  }
  // Roads (ADR 0023 slice 2b): paved cells survive
  // snapshot v19 AVRD round-trip + restore; v18 bytes
  // (no AVRD) migrate empty roads after v18 hash verify;
  // corrupt AVRD / road-under-building fail closed.
  {
    Sim road(11);
    road.enqueue({1, CommandType::kBuildHomes, 100, 0});
    road.enqueue({2, CommandType::kPaveRoad,
                  pack_road_segment(2, 3, 9, 3), 0});
    road.enqueue({3, CommandType::kPaveRoad,
                  pack_road_segment(9, 3, 9, 8), 0});
    for (int i = 0; i < 100; ++i) road.tick();
    assert(road.roads().total_cells() == 13);
    Snapshot rsnap2 = snapshot_of(road, 11);
    auto rbytes2 = encode_snapshot(rsnap2);
    assert(!rbytes2.empty() && rbytes2[4] == 20);
    Snapshot rback2;
    assert(decode_snapshot(rbytes2.data(), rbytes2.size(),
                           &rback2));
    assert(rback2.roads.total_cells() == 13 &&
           rback2.roads.is_road(0, 9, 8) &&
           rback2.state_hash == road.state_hash());
    Sim rrestored = Sim::restore(
        rback2.seed, rback2.tick, rback2.cohorts,
        rback2.districts, rback2.treasury,
        rback2.income_tax_per_mille,
        rback2.property_tax_milli_per_home,
        rback2.construction, rback2.zoning,
        rback2.placement, rback2.registry, rback2.roads);
    assert(rrestored.state_hash() == road.state_hash() &&
           rrestored.roads().total_cells() == 13);
    // v18 fixture: strip AVRD, stamp v18 hash + version.
    const size_t avrd_len =
        kRoadPayloadHeader +
        static_cast<size_t>(rsnap2.roads.district_count()) *
            (kPlacementCellsPerDistrict / 64) * 8;
    std::vector<uint8_t> v18(
        rbytes2.begin(),
        rbytes2.end() - avrd_len - kObjectivesPayloadSize);
    const uint64_t h18 = snapshot_hash_v18(rsnap2);
    for (int i = 0; i < 8; ++i)
      v18[128 + i] = static_cast<uint8_t>(h18 >> (8 * i));
    v18[4] = 18;
    Snapshot mig18;
    assert(decode_snapshot(v18.data(), v18.size(), &mig18));
    assert(mig18.roads.total_cells() == 0 &&
           mig18.roads.district_count() ==
               mig18.placement.district_count());
    assert(mig18.state_hash == snapshot_hash(mig18));
    v18[128] ^= 0xFF;
    assert(!decode_snapshot(v18.data(), v18.size(), &mig18));
    // Corrupt AVOB word fails closed (last byte, v20).
    auto bad_rd = rbytes2;
    bad_rd[bad_rd.size() - 1] ^= 0xFF;
    Snapshot out_rd;
    assert(!decode_snapshot(bad_rd.data(), bad_rd.size(),
                            &out_rd));
    // Objectives-paid (ADR 0020 slice 5b): v20 AVOB
    // round-trips the mark; v19 bytes (strip AVOB, stamp
    // v19 hash + version) migrate paid = already achieved
    // (road city pop < 1k, so 0), corrupt v19 hash fails.
    assert(rback2.objectives_paid == 0);
    std::vector<uint8_t> v19(
        rbytes2.begin(),
        rbytes2.end() - kObjectivesPayloadSize);
    const uint64_t h19 = snapshot_hash_v19(rsnap2);
    for (int i = 0; i < 8; ++i)
      v19[128 + i] = static_cast<uint8_t>(h19 >> (8 * i));
    v19[4] = 19;
    Snapshot mig19;
    assert(decode_snapshot(v19.data(), v19.size(), &mig19));
    assert(mig19.objectives_paid == 0);
    assert(mig19.state_hash == snapshot_hash(mig19));
    v19[128] ^= 0xFF;
    assert(!decode_snapshot(v19.data(), v19.size(), &mig19));
    // Paid mark survives encode/decode + restore exactly.
    Snapshot paid_snap = rsnap2;
    paid_snap.objectives_paid = 3;
    paid_snap.state_hash = snapshot_hash(paid_snap);
    auto paid_bytes = encode_snapshot(paid_snap);
    assert(!paid_bytes.empty() && paid_bytes[4] == 20);
    Snapshot paid_back;
    assert(decode_snapshot(paid_bytes.data(),
                           paid_bytes.size(), &paid_back));
    assert(paid_back.objectives_paid == 3);
    assert(paid_back.state_hash == paid_snap.state_hash);
    // Mature v19 city (pop 1200, objective 1 already
    // achieved) migrates paid=1: no retroactive grant.
    Snapshot mature = rsnap2;
    if (mature.cohorts.residents.empty())
      mature.cohorts.append_row(0);
    mature.cohorts.residents[0] = 1200;
    mature.population = 1200;
    mature.objectives_paid = 0;
    mature.state_hash = snapshot_hash(mature);
    auto mature_bytes = encode_snapshot(mature);
    assert(!mature_bytes.empty());
    std::vector<uint8_t> mature_v19(
        mature_bytes.begin(),
        mature_bytes.end() - kObjectivesPayloadSize);
    const uint64_t mh19 = snapshot_hash_v19(mature);
    for (int i = 0; i < 8; ++i)
      mature_v19[128 + i] =
          static_cast<uint8_t>(mh19 >> (8 * i));
    mature_v19[4] = 19;
    Snapshot mature_back;
    assert(decode_snapshot(mature_v19.data(),
                           mature_v19.size(),
                           &mature_back));
    assert(mature_back.objectives_paid == 1);
    assert(mature_back.state_hash ==
           snapshot_hash(mature_back));
    // Out-of-range paid cannot encode.
    paid_snap.objectives_paid = 99;
    paid_snap.state_hash = snapshot_hash(paid_snap);
    assert(encode_snapshot(paid_snap).empty());
    // Road under a reserved building cell cannot encode.
    Sim clash(11);
    clash.enqueue({1, CommandType::kBuildHomes, 10, 0, 4, 4});
    for (int i = 0; i < 10; ++i) clash.tick();
    Snapshot csnap = snapshot_of(clash, 11);
    RoadGrid croads(csnap.placement.district_count());
    PlacementGrid empty_grid(csnap.placement.district_count());
    assert(croads.add_segment(empty_grid, 0, 4, 4, 4, 4));
    csnap.roads = croads;
    csnap.state_hash = snapshot_hash(csnap);
    assert(encode_snapshot(csnap).empty());
  }
  // Placed build (ADR 0021 slice 2b-ii): cell reserved in
  // queue + grid survives save/restore, completes to
  // occupied identically on both twins.
  {
    Sim placed(7);
    placed.enqueue({1, CommandType::kBuildHomes, 10, 0, 5, 9});
    for (int i = 0; i < 100; ++i) placed.tick();
    assert(placed.placement().reserved(0, 5, 9));
    Snapshot psnap = snapshot_of(placed, 7);
    auto pbytes = encode_snapshot(psnap);
    assert(!pbytes.empty() && pbytes[4] == 20);
    Snapshot pback;
    assert(decode_snapshot(pbytes.data(), pbytes.size(), &pback));
    assert(pback.construction.rows.size() == 1 &&
           pback.construction.rows[0].cell_x == 5 &&
           pback.construction.rows[0].cell_z == 9);
    assert(pback.placement.reserved(0, 5, 9));
    assert(pback.state_hash == placed.state_hash());
    Sim prestored = Sim::restore(
        pback.seed, pback.tick, pback.cohorts, pback.districts,
        pback.treasury, pback.income_tax_per_mille,
        pback.property_tax_milli_per_home, pback.construction,
        pback.zoning, pback.placement);
    assert(prestored.state_hash() == placed.state_hash());
    for (int i = 0; i < 30000; ++i) {
      placed.tick();
      prestored.tick();
    }
    assert(placed.placement().occupied(0, 5, 9) &&
           prestored.placement().occupied(0, 5, 9));
    assert(prestored.state_hash() == placed.state_hash());
    // Registry (ADR 0022 slice 4b-ii): completion recorded
    // a player entry; snapshot v18 round-trips it; demolish
    // at the cell drops it with the rect.
    assert(placed.placed_registry().size() == 1 &&
           !placed.placed_registry()[0].auto_built &&
           placed.placed_registry()[0].kind == 0 &&
           placed.placed_registry()[0].cell_x == 5 &&
           placed.placed_registry()[0].cell_z == 9);
    Snapshot rsnap = snapshot_of(placed, 7);
    auto rbytes = encode_snapshot(rsnap);
    assert(!rbytes.empty() && rbytes[4] == 20);
    Snapshot rback;
    assert(decode_snapshot(rbytes.data(), rbytes.size(),
                           &rback));
    assert(rback.registry.size() == 1 &&
           rback.state_hash == placed.state_hash());
    placed.enqueue({placed.tick_count() + 1,
                    CommandType::kBuildHomes, -10, 0, 5, 9});
    placed.tick();
    assert(!placed.placement().occupied(0, 5, 9));
    assert(placed.placed_registry().empty());
    // Inconsistent grid (reservation dropped) cannot encode.
    Snapshot broken = psnap;
    broken.placement = PlacementGrid(0);
    broken.state_hash = snapshot_hash(broken);
    assert(encode_snapshot(broken).empty());
  }
  // Placed service footprint (ADR 0021 slice 5b): 2x2
  // reserved rect survives save/restore; a grid missing
  // part of the rect cannot encode (cross-check).
  {
    Sim svc(13);
    svc.enqueue(
        {1, CommandType::kAddFoodCapacity, 10, 0, 8, 9});
    for (int i = 0; i < 100; ++i) svc.tick();
    assert(svc.placement().total_reserved() == 4);
    Snapshot ssnap = snapshot_of(svc, 13);
    auto sbytes = encode_snapshot(ssnap);
    assert(!sbytes.empty());
    Snapshot sback;
    assert(decode_snapshot(sbytes.data(), sbytes.size(),
                           &sback));
    assert(sback.placement.total_reserved() == 4);
    assert(sback.placement.rect_reserved(0, 8, 9, 2, 2));
    assert(sback.state_hash == svc.state_hash());
    Snapshot partial = ssnap;
    PlacementGrid one(1);
    assert(one.reserve(0, 8, 9));
    partial.placement = one;
    partial.state_hash = snapshot_hash(partial);
    assert(encode_snapshot(partial).empty());
  }
  // v10 migration fixture: same header/payloads minus AVCQ,
  // queue migrates empty after the v10 hash verifies.
  {
    uint32_t cc10 = 0;
    for (int i = 3; i >= 0; --i)
      cc10 = (cc10 << 8) | bytes[136 + 8 + i];
    const size_t clen10 = 16 + static_cast<size_t>(cc10) * 36 + 8;
    std::vector<uint8_t> v10(bytes.begin(), bytes.begin() + 136);
    v10.insert(v10.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen10);
    auto dt3_10 = encode_district_snapshot_v3(snap.districts);
    v10.insert(v10.end(), dt3_10.begin(), dt3_10.end());
    const uint64_t h10 = snapshot_hash_v10(snap);
    for (int i = 0; i < 8; ++i)
      v10[128 + i] = static_cast<uint8_t>(h10 >> (8 * i));
    v10[4] = 10;
    Snapshot mig10;
    assert(decode_snapshot(v10.data(), v10.size(), &mig10));
    assert(mig10.construction.rows.empty());
    // v10/v11 migrate ceilings = built (1000 homes/200 jobs).
    assert(mig10.zoning.ceilings_of(0)[0] == 1000 &&
           mig10.zoning.ceilings_of(0)[1] == 200);
    assert(mig10.state_hash == snapshot_hash(mig10));
    v10[128] ^= 0xFF;
    assert(!decode_snapshot(v10.data(), v10.size(), &mig10));
  }
  // v11 migration fixture: v12 bytes minus AVZN (24 B empty
  // zoning), v11 hash; ceilings migrate to built capacity.
  {
    uint32_t cc11 = 0;
    for (int i = 3; i >= 0; --i)
      cc11 = (cc11 << 8) | bytes[136 + 8 + i];
    const size_t clen11 = 16 + static_cast<size_t>(cc11) * 36 + 8;
    std::vector<uint8_t> v11(bytes.begin(), bytes.begin() + 136);
    v11.insert(v11.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen11);
    auto dt3_11 = encode_district_snapshot_v3(snap.districts);
    v11.insert(v11.end(), dt3_11.begin(), dt3_11.end());
    auto q11 = encode_construction_snapshot_v1(snap.construction);
    v11.insert(v11.end(), q11.begin(), q11.end());
    const uint64_t h11 = snapshot_hash_v11(snap);
    for (int i = 0; i < 8; ++i)
      v11[128 + i] = static_cast<uint8_t>(h11 >> (8 * i));
    v11[4] = 11;
    Snapshot mig11;
    assert(decode_snapshot(v11.data(), v11.size(), &mig11));
    assert(mig11.zoning.ceilings_of(0)[0] == 1000 &&
           mig11.zoning.ceilings_of(0)[1] == 200);
    assert(mig11.state_hash == snapshot_hash(mig11));
    v11[128] ^= 0xFF;
    assert(!decode_snapshot(v11.data(), v11.size(), &mig11));
  }
  // v12 migration fixture: AVDT v3 (no utilities) + AVZN;
  // power/water migrate to homes+jobs = 1200.
  {
    uint32_t cc12 = 0;
    for (int i = 3; i >= 0; --i)
      cc12 = (cc12 << 8) | bytes[136 + 8 + i];
    const size_t clen12 = 16 + static_cast<size_t>(cc12) * 36 + 8;
    std::vector<uint8_t> v12(bytes.begin(), bytes.begin() + 136);
    v12.insert(v12.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen12);
    auto dt3_12 = encode_district_snapshot_v3(snap.districts);
    v12.insert(v12.end(), dt3_12.begin(), dt3_12.end());
    auto q12 = encode_construction_snapshot_v1(snap.construction);
    v12.insert(v12.end(), q12.begin(), q12.end());
    auto z12 = encode_zoning_snapshot(snap.zoning);
    v12.insert(v12.end(), z12.begin(), z12.end());
    const uint64_t h12 = snapshot_hash_v12(snap);
    for (int i = 0; i < 8; ++i)
      v12[128 + i] = static_cast<uint8_t>(h12 >> (8 * i));
    v12[4] = 12;
    Snapshot mig12;
    assert(decode_snapshot(v12.data(), v12.size(), &mig12));
    assert(mig12.districts.power_capacity[0] == 1200 &&
           mig12.districts.water_capacity[0] == 1200);
    assert(mig12.state_hash == snapshot_hash(mig12));
    v12[128] ^= 0xFF;
    assert(!decode_snapshot(v12.data(), v12.size(), &mig12));
  }
  // v13 migration fixture: AVDT v4 (no grid position);
  // spiral cells assigned by row order, hash re-based.
  {
    uint32_t cc13 = 0;
    for (int i = 3; i >= 0; --i)
      cc13 = (cc13 << 8) | bytes[136 + 8 + i];
    const size_t clen13 = 16 + static_cast<size_t>(cc13) * 36 + 8;
    std::vector<uint8_t> v13(bytes.begin(), bytes.begin() + 136);
    v13.insert(v13.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen13);
    auto dt4_13 = encode_district_snapshot_v4(snap.districts);
    v13.insert(v13.end(), dt4_13.begin(), dt4_13.end());
    auto q13 = encode_construction_snapshot_v1(snap.construction);
    v13.insert(v13.end(), q13.begin(), q13.end());
    auto z13 = encode_zoning_snapshot(snap.zoning);
    v13.insert(v13.end(), z13.begin(), z13.end());
    const uint64_t h13 = snapshot_hash_v13(snap);
    for (int i = 0; i < 8; ++i)
      v13[128 + i] = static_cast<uint8_t>(h13 >> (8 * i));
    v13[4] = 13;
    Snapshot mig13;
    assert(decode_snapshot(v13.data(), v13.size(), &mig13));
    assert(mig13.districts.grid_x[0] == 0 &&
           mig13.districts.grid_y[0] == 0);
    assert(mig13.state_hash == snapshot_hash(mig13));
    v13[128] ^= 0xFF;
    assert(!decode_snapshot(v13.data(), v13.size(), &mig13));
  }
  // v15/v14 migration fixtures: AVDT v6 (no goods stock,
  // migrates 0) / AVDT v5 (no transit, migrates 0); corrupt
  // old hash fails closed.
  for (int ver = 15; ver >= 14; --ver) {
    uint32_t cc = 0;
    for (int i = 3; i >= 0; --i)
      cc = (cc << 8) | bytes[136 + 8 + i];
    const size_t clen = 16 + static_cast<size_t>(cc) * 36 + 8;
    std::vector<uint8_t> old(bytes.begin(), bytes.begin() + 136);
    old.insert(old.end(), bytes.begin() + 136,
               bytes.begin() + 136 + clen);
    auto dt = ver == 15
                  ? encode_district_snapshot_v6(snap.districts)
                  : encode_district_snapshot_v5(snap.districts);
    old.insert(old.end(), dt.begin(), dt.end());
    auto q = encode_construction_snapshot_v1(snap.construction);
    old.insert(old.end(), q.begin(), q.end());
    auto z = encode_zoning_snapshot(snap.zoning);
    old.insert(old.end(), z.begin(), z.end());
    const uint64_t h = ver == 15 ? snapshot_hash_v15(snap)
                                 : snapshot_hash_v14(snap);
    for (int i = 0; i < 8; ++i)
      old[128 + i] = static_cast<uint8_t>(h >> (8 * i));
    old[4] = static_cast<uint8_t>(ver);
    Snapshot mig;
    assert(decode_snapshot(old.data(), old.size(), &mig));
    assert(mig.districts.goods_stock[0] == 0);
    if (ver == 14) assert(mig.districts.transit_capacity[0] == 0);
    assert(mig.state_hash == snapshot_hash(mig));
    old[128] ^= 0xFF;
    assert(!decode_snapshot(old.data(), old.size(), &mig));
  }
  // v9/v8/v7 migration fixtures: AVCS payload from the v11 bytes
  // plus a legacy AVDT v2 district payload; condition migrates
  // to 1000, v7 also treasury 0 / tax 100. Corrupt old hash
  // fails closed.
  {
    uint32_t ccount = 0;
    for (int i = 3; i >= 0; --i)
      ccount = (ccount << 8) | bytes[136 + 8 + i];
    const size_t clen = 16 + static_cast<size_t>(ccount) * 36 + 8;
    {
      std::vector<uint8_t> v9(bytes.begin(), bytes.begin() + 120);
      const uint64_t h9 = snapshot_hash_v9(snap);
      for (int i = 0; i < 8; ++i)
        v9.push_back(static_cast<uint8_t>(h9 >> (8 * i)));
      v9.insert(v9.end(), bytes.begin() + 136,
                bytes.begin() + 136 + clen);
      auto dt3_9 = encode_district_snapshot_v3(snap.districts);
      v9.insert(v9.end(), dt3_9.begin(), dt3_9.end());
      v9[4] = 9;
      Snapshot mig9;
      assert(decode_snapshot(v9.data(), v9.size(), &mig9));
      assert(mig9.property_tax_milli_per_home == 1000);
      assert(mig9.state_hash == snapshot_hash(mig9));
      v9[120] ^= 0xFF;
      assert(!decode_snapshot(v9.data(), v9.size(), &mig9));
    }
    auto dt2 = encode_district_snapshot_v2(snap.districts);
    std::vector<uint8_t> v8(bytes.begin(), bytes.begin() + 120);
    const uint64_t h8 = snapshot_hash_v8(snap);
    for (int i = 0; i < 8; ++i)
      v8.push_back(static_cast<uint8_t>(h8 >> (8 * i)));
    v8.insert(v8.end(), bytes.begin() + 136,
              bytes.begin() + 136 + clen);
    v8.insert(v8.end(), dt2.begin(), dt2.end());
    v8[4] = 8;
    Snapshot mig8;
    assert(decode_snapshot(v8.data(), v8.size(), &mig8));
    assert(mig8.districts.condition[0].worst() == 1000);
    assert(mig8.state_hash == snapshot_hash(mig8));
    v8[120] ^= 0xFF;
    assert(!decode_snapshot(v8.data(), v8.size(), &mig8));
    std::vector<uint8_t> v7(bytes.begin(), bytes.begin() + 104);
    const uint64_t h7 = snapshot_hash_v7(snap);
    for (int i = 0; i < 8; ++i)
      v7.push_back(static_cast<uint8_t>(h7 >> (8 * i)));
    v7.insert(v7.end(), bytes.begin() + 136,
              bytes.begin() + 136 + clen);
    v7.insert(v7.end(), dt2.begin(), dt2.end());
    v7[4] = 7;
    Snapshot mig7;
    assert(decode_snapshot(v7.data(), v7.size(), &mig7));
    assert(mig7.treasury == 0 && mig7.income_tax_per_mille == 100);
    assert(mig7.state_hash == snapshot_hash(mig7));
    v7[104] ^= 0xFF;
    assert(!decode_snapshot(v7.data(), v7.size(), &mig7));
  }
  // v1 migration fixture: seed 42, tick 10000, pop 500, homes 1000,
  // old scalar hash. Decodes to one founding cohort (employed 300)
  // and re-encodes as v2 that round-trips.
  const uint8_t v1[] = {65,86,83,83,1,0,0,0,42,0,0,0,0,0,0,0,16,39,0,0,
      0,0,0,0,244,1,0,0,0,0,0,0,232,3,0,0,0,0,0,0,172,178,168,49,30,
      120,156,116};
  Snapshot mig;
  assert(decode_snapshot(v1, sizeof(v1), &mig));
  assert(mig.population == 500 && mig.homes == 1000 && mig.tick == 10000);
  assert(mig.cohorts.size() == 1 && mig.cohorts.residents[0] == 500);
  assert(mig.cohorts.employed[0] == 300 && mig.cohorts.income[0] == 0);
  Sim mig_sim = Sim::restore(mig.seed, mig.tick, mig.cohorts, mig.homes);
  assert(mig_sim.state_hash() == mig.state_hash);
  auto v2 = encode_snapshot(mig);
  Snapshot mig2;
  assert(!v2.empty() && decode_snapshot(v2.data(), v2.size(), &mig2));
  assert(mig2.state_hash == mig.state_hash);
  // v2 migration: hand-built v2 bytes (no jobs field, v2 hash)
  // decode with jobs=0 and re-encode as v3 round-tripping.
  {
    Snapshot v2snap = mig;  // jobs=0, cohorts from v1 migration
    std::vector<uint8_t> v2b = {'A','V','S','S',2,0,0,0};
    auto put64 = [&](uint64_t v) {
      for (int i = 0; i < 8; ++i) v2b.push_back(uint8_t(v >> (8*i)));
    };
    put64(v2snap.seed); put64(v2snap.tick);
    put64(uint64_t(v2snap.population)); put64(uint64_t(v2snap.homes));
    put64(snapshot_hash_v2(v2snap));
    auto payload = encode_cohort_snapshot_v1(v2snap.cohorts);  // AVCS v1
    v2b.insert(v2b.end(), payload.begin(), payload.end());
    Snapshot migv2;
    assert(decode_snapshot(v2b.data(), v2b.size(), &migv2));
    assert(migv2.jobs == 0 && migv2.state_hash == mig.state_hash);
    auto v3 = encode_snapshot(migv2);
    Snapshot migv3;
    assert(!v3.empty() && v3[4] == 20);
    assert(decode_snapshot(v3.data(), v3.size(), &migv3));
    assert(migv3.state_hash == mig.state_hash);
    // v3 migration: hand-built v3 bytes (jobs, no services, v3
    // hash) decode with services=0 and re-hash under v4.
    std::vector<uint8_t> v3b = {'A','V','S','S',3,0,0,0};
    auto put64b = [&](uint64_t v) {
      for (int i = 0; i < 8; ++i) v3b.push_back(uint8_t(v >> (8*i)));
    };
    put64b(v2snap.seed); put64b(v2snap.tick);
    put64b(uint64_t(v2snap.population)); put64b(uint64_t(v2snap.homes));
    put64b(0);  // jobs
    put64b(snapshot_hash_v3(v2snap));
    v3b.insert(v3b.end(), payload.begin(), payload.end());
    Snapshot migv3b;
    assert(decode_snapshot(v3b.data(), v3b.size(), &migv3b));
    assert(migv3b.services.food_capacity == 0 &&
           migv3b.state_hash == mig.state_hash);
    v3b[55] ^= 0xFF;  // corrupt v3 hash: fails closed
    assert(!decode_snapshot(v3b.data(), v3b.size(), &migv3b));
    v2b[47] ^= 0xFF;  // corrupt v2 hash: fails closed
    assert(!decode_snapshot(v2b.data(), v2b.size(), &migv3));
    // v4 migration: hand-built v4 bytes (services, scalar v4
    // hash, no district payload) decode to a district-0 row
    // and re-encode as v6 round-tripping.
    Snapshot v4snap = mig;
    v4snap.services = {600, 300, 150};
    std::vector<uint8_t> v4b = {'A','V','S','S',4,0,0,0};
    auto put64c = [&](uint64_t v) {
      for (int i = 0; i < 8; ++i) v4b.push_back(uint8_t(v >> (8*i)));
    };
    put64c(v4snap.seed); put64c(v4snap.tick);
    put64c(uint64_t(v4snap.population));
    put64c(uint64_t(v4snap.homes)); put64c(0);  // jobs
    put64c(600); put64c(300); put64c(150);
    put64c(snapshot_hash_v4(v4snap));
    v4b.insert(v4b.end(), payload.begin(), payload.end());
    Snapshot migv4;
    assert(decode_snapshot(v4b.data(), v4b.size(), &migv4));
    assert(migv4.districts.size() == 1 &&
           migv4.districts.food_capacity[0] == 600 &&
           migv4.districts.education_capacity[0] == 150);
    auto v6 = encode_snapshot(migv4);
    Snapshot migv6;
    assert(!v6.empty() && v6[4] == 20);
    assert(decode_snapshot(v6.data(), v6.size(), &migv6));
    assert(migv6.state_hash == migv4.state_hash);
    // v5 migration: hand-built v5 bytes (80-byte header, AVDT
    // v1 district payload, v5 hash) decode and re-encode v6.
    {
      Snapshot v5snap = migv4;
      std::vector<uint8_t> v5b = {'A','V','S','S',5,0,0,0};
      auto put64d = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i)
          v5b.push_back(uint8_t(v >> (8*i)));
      };
      put64d(v5snap.seed); put64d(v5snap.tick);
      put64d(uint64_t(v5snap.population));
      put64d(uint64_t(v5snap.homes)); put64d(uint64_t(v5snap.jobs));
      put64d(600); put64d(300); put64d(150);
      put64d(snapshot_hash_v5(v5snap));
      v5b.insert(v5b.end(), payload.begin(), payload.end());
      // AVDT v1 payload for the single district-0 row.
      std::vector<uint8_t> dt = {'A','V','D','T',1,0,0,0,
                                 1,0,0,0,0,0,0,0};
      auto put32d = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i)
          dt.push_back(uint8_t(v >> (8*i)));
      };
      auto put64e = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i)
          dt.push_back(uint8_t(v >> (8*i)));
      };
      put32d(0);
      put64e(uint64_t(v5snap.homes)); put64e(uint64_t(v5snap.jobs));
      put64e(600); put64e(300); put64e(150);
      put64e(v5snap.districts.state_hash_v5());
      v5b.insert(v5b.end(), dt.begin(), dt.end());
      Snapshot migv5;
      assert(decode_snapshot(v5b.data(), v5b.size(), &migv5));
      assert(migv5.districts.size() == 1 &&
             migv5.districts.leisure_capacity[0] == 0 &&
             migv5.state_hash == migv4.state_hash);
      v5b[79] ^= 0xFF;  // corrupt v5 hash: fails closed
      assert(!decode_snapshot(v5b.data(), v5b.size(), &migv5));
    }
    // v6 migration: 112-byte header, AVCS v1 payload, AVDT v2
    // district payload, v6 hash -> default bands, v7 re-hash.
    {
      Snapshot v6snap = migv4;
      std::vector<uint8_t> v6b = {'A','V','S','S',6,0,0,0};
      auto put64f = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i)
          v6b.push_back(uint8_t(v >> (8*i)));
      };
      put64f(v6snap.seed); put64f(v6snap.tick);
      put64f(uint64_t(v6snap.population));
      put64f(uint64_t(v6snap.homes)); put64f(uint64_t(v6snap.jobs));
      put64f(600); put64f(300); put64f(150);
      put64f(0); put64f(0); put64f(0); put64f(0);
      put64f(snapshot_hash_v6(v6snap));
      v6b.insert(v6b.end(), payload.begin(), payload.end());
      auto dt2 = encode_district_snapshot_v2(v6snap.districts);
      v6b.insert(v6b.end(), dt2.begin(), dt2.end());
      Snapshot migv6b;
      assert(decode_snapshot(v6b.data(), v6b.size(), &migv6b));
      assert(migv6b.cohorts.age_band[0] == 2 &&
             migv6b.cohorts.income_band[0] == 2 &&
             migv6b.state_hash == migv4.state_hash);
      v6b[111] ^= 0xFF;  // corrupt v6 hash: fails closed
      assert(!decode_snapshot(v6b.data(), v6b.size(), &migv6b));
    }
    v4b[79] ^= 0xFF;  // corrupt v4 hash: fails closed
    assert(!decode_snapshot(v4b.data(), v4b.size(), &migv4));
  }
  // Corrupt v1 hash fails closed.
  uint8_t bad_v1[sizeof(v1)];
  for (size_t i = 0; i < sizeof(v1); ++i) bad_v1[i] = v1[i];
  bad_v1[47] ^= 0xFF;
  assert(!decode_snapshot(bad_v1, sizeof(bad_v1), &mig2));
  // ADR 0014 slice 1: load-or-found. No save -> founding;
  // valid blob -> loaded hash-exact; corrupt/empty ->
  // founding with fallback recorded, founding untouched.
  {
    Sim founding(7);
    founding.enqueue({1, CommandType::kAddResidents, 123});
    for (int i = 0; i < 3600; ++i) founding.tick();
    const uint64_t founding_hash = founding.state_hash();
    auto none = load_or_found(nullptr, founding);
    assert(none.outcome == CityLoadOutcome::kFoundedNoSave);
    assert(none.sim.state_hash() == founding_hash);
    auto loaded = load_or_found(&bytes, founding);
    assert(loaded.outcome == CityLoadOutcome::kLoaded);
    assert(loaded.sim.state_hash() == snap.state_hash);
    assert(loaded.sim.tick_count() == 10000);
    auto corrupt = bytes;
    corrupt[200] ^= 0xFF;
    auto fb = load_or_found(&corrupt, founding);
    assert(fb.outcome == CityLoadOutcome::kFallbackCorrupt);
    assert(fb.sim.state_hash() == founding_hash);
    std::vector<uint8_t> empty;
    auto fe = load_or_found(&empty, founding);
    assert(fe.outcome == CityLoadOutcome::kFallbackCorrupt);
    assert(fe.sim.state_hash() == founding_hash);
    std::vector<uint8_t> truncated(bytes.begin(),
                                   bytes.begin() + 100);
    auto ft = load_or_found(&truncated, founding);
    assert(ft.outcome == CityLoadOutcome::kFallbackCorrupt);
    std::printf("load-or-found loaded=%016llx founding=%016llx\n",
                (unsigned long long)loaded.sim.state_hash(),
                (unsigned long long)founding_hash);
  }
  std::printf("SNAPSHOT TESTS PASSED\n");
  return 0;
}
