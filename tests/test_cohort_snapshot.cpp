#include <cassert>
#include <cstdio>
#include "astivale/sim/cohort_snapshot.hpp"
using namespace astivale::sim;
int main() {
  CohortTable t;
  t.resize(3);
  t.district = {0, 0, 7};
  t.residents = {1200, 0, 987654};
  t.employed = {700, 0, 500000};
  t.income = {int64_t{3000} << 32, 0, int64_t{12345} << 32};
  auto bytes = encode_cohort_snapshot(t);
  assert(bytes.size() == 16 + 3 * 28 + 8);
  CohortTable back;
  assert(decode_cohort_snapshot(bytes.data(), bytes.size(), &back));
  assert(back.state_hash() == t.state_hash());
  assert(back.total_residents() == t.total_residents());
  assert(back.district[2] == 7 && back.employed[0] == 700);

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
