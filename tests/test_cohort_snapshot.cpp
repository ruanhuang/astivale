// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "astivale/sim/cohort_snapshot.hpp"
using namespace astivale::sim;
int main() {
  CohortTable t;
  t.resize(3);
  t.district = {0, 0, 7};
  t.age_band = {0, 2, 5};
  t.income_band = {0, 2, 4};
  t.residents = {1200, 0, 987654};
  t.employed = {700, 0, 500000};
  t.income = {int64_t{3000} << 32, 0, int64_t{12345} << 32};
  auto bytes = encode_cohort_snapshot(t);
  assert(bytes.size() == 16 + 3 * 36 + 8 && bytes[4] == 2);
  CohortTable back;
  assert(decode_cohort_snapshot(bytes.data(), bytes.size(), &back));
  assert(back.state_hash() == t.state_hash());
  assert(back.total_residents() == t.total_residents());
  assert(back.district[2] == 7 && back.employed[0] == 700);
  assert(back.age_band[0] == 0 && back.age_band[2] == 5 &&
         back.income_band[0] == 0 && back.income_band[2] == 4);
  // v1 payload (pre-band) decodes with default bands 2/2 and
  // re-encodes as v2; corrupt v1 hash fails closed.
  auto v1 = encode_cohort_snapshot_v1(t);
  assert(v1.size() == 16 + 3 * 28 + 8 && v1[4] == 1);
  CohortTable mig;
  assert(decode_cohort_snapshot(v1.data(), v1.size(), &mig));
  assert(mig.age_band[0] == 2 && mig.income_band[2] == 2);
  assert(mig.total_residents() == t.total_residents());
  v1[v1.size() - 1] ^= 0xFF;
  assert(!decode_cohort_snapshot(v1.data(), v1.size(), &mig));
  // Out-of-range bands never encode / never hold invariants.
  CohortTable bad_band = t;
  bad_band.age_band[0] = 6;
  assert(!bad_band.invariants_hold());
  assert(encode_cohort_snapshot(bad_band).empty());
  bad_band.age_band[0] = 2; bad_band.income_band[0] = 5;
  assert(!bad_band.invariants_hold());
  bad_band.income_band[0] = -1;
  assert(!bad_band.invariants_hold());

  // Empty table round-trips.
  CohortTable empty;
  auto eb = encode_cohort_snapshot(empty);
  assert(eb.size() == 24);
  assert(decode_cohort_snapshot(eb.data(), eb.size(), &back));
  assert(back.size() == 0);

  // Corruption anywhere after the magic fails closed and leaves
  // the output untouched.
  for (size_t i = 4; i < bytes.size(); ++i) {
    auto bad = bytes;
    bad[i] ^= 0xFF;
    CohortTable out;
    out.resize(1);
    out.residents[0] = 5;
    assert(!decode_cohort_snapshot(bad.data(), bad.size(), &out));
    assert(out.size() == 1 && out.residents[0] == 5);
  }
  // Truncation / extension / null fail closed.
  assert(!decode_cohort_snapshot(bytes.data(), bytes.size() - 1, &back));
  auto longer = bytes;
  longer.push_back(0);
  assert(!decode_cohort_snapshot(longer.data(), longer.size(), &back));
  assert(!decode_cohort_snapshot(nullptr, bytes.size(), &back));
  assert(!decode_cohort_snapshot(bytes.data(), bytes.size(), nullptr));

  // Broken table encodes to nothing (never persisted).
  CohortTable broken;
  broken.resize(1);
  broken.residents[0] = 10;
  broken.employed[0] = 11;  // employed > residents
  assert(encode_cohort_snapshot(broken).empty());

  // Monthly step after restore matches stepping the original.
  CohortTable a = t, b;
  assert(decode_cohort_snapshot(bytes.data(), bytes.size(), &b));
  auto ra = cohort_monthly_step(&a, 42, 12, 9, 7);
  auto rb = cohort_monthly_step(&b, 42, 12, 9, 7);
  assert(ra.applied && rb.applied);
  assert(ra.births == rb.births && ra.deaths == rb.deaths);
  assert(a.state_hash() == b.state_hash());
  std::printf("COHORT SNAPSHOT TESTS PASSED\n");
  return 0;
}
