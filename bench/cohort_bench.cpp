// Cohort monthly-step scale bench (Phase 1): a 1M-resident city as
// aggregate cohorts (districts x age bands x income bands), stepped
// month by month. Host timing is a relative baseline only, never
// device evidence; correctness (exact accounting, invariants,
// determinism across two identical runs) is asserted every run.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "astivale/sim/snapshot.hpp"

using namespace astivale::sim;

namespace {

CohortTable make_city() {
  // 64 districts x 16 age bands x 8 income bands = 8192 cohorts,
  // ~1M residents distributed deterministically.
  CohortTable t;
  t.resize(64 * 16 * 8);
  size_t i = 0;
  for (int d = 0; d < 64; ++d)
    for (int age = 0; age < 16; ++age)
      for (int inc = 0; inc < 8; ++inc, ++i) {
        t.district[i] = d;
        t.age_band[i] = age % 6;
        t.income_band[i] = inc % 5;
        int64_t residents = 40 + ((d * 31 + age * 17 + inc * 13) % 160);
        t.residents[i] = residents;
        t.employed[i] = (age >= 4 && age <= 12) ? residents * 3 / 5 : 0;
        t.income[i] = (int64_t{1500} + inc * 900) << 32;
      }
  return t;
}

bool run_year(CohortTable* t, double* ms_out) {
  auto start = std::chrono::steady_clock::now();
  for (uint64_t month = 1; month <= 12; ++month) {
    int64_t before = t->total_residents();
    auto r = cohort_monthly_step(t, 42, month * 3600, 11, 8);
    if (!r.applied || !t->invariants_hold()) return false;
    if (t->total_residents() != before + r.births - r.deaths)
      return false;
    // Employment at scale: jobs = 45% of residents, participation
    // 600 permille, exact assigned count every month.
    int64_t jobs = t->total_residents() * 45 / 100;
    auto e = assign_employment(t, jobs, 600);
    if (!e.applied || e.assigned != jobs || !t->invariants_hold())
      return false;
  }
  *ms_out = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start)
                .count();
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  bool quick = argc > 1 && std::strcmp(argv[1], "--quick") == 0;
  (void)quick;  // same workload; it is already CI-sized
  CohortTable a = make_city();
  CohortTable b = make_city();
  int64_t pop0 = a.total_residents();
  double ms_a = 0, ms_b = 0;
  if (!run_year(&a, &ms_a) || !run_year(&b, &ms_b)) {
    std::printf("COHORT BENCH FAIL invariants/accounting\n");
    return 1;
  }
  if (a.state_hash() != b.state_hash()) {
    std::printf("COHORT BENCH FAIL determinism\n");
    return 1;
  }
  auto snap = encode_cohort_snapshot(a);
  CohortTable restored;
  if (!decode_cohort_snapshot(snap.data(), snap.size(), &restored) ||
      restored.state_hash() != a.state_hash()) {
    std::printf("COHORT BENCH FAIL snapshot roundtrip\n");
    return 1;
  }
  // Full Sim snapshot v11 round-trip at 1M scale (P4, ADR 0004):
  // 64 district rows with homes/jobs/services, header sums,
  // hash and both payloads must survive byte-exact state.
  DistrictTable districts;
  for (int d = 0; d < 64; ++d) {
    districts.append_row(d);
    districts.homes[d] = 6250;
    districts.jobs[d] = 7000;
    districts.food_capacity[d] = 16000;
    districts.health_capacity[d] = 16000;
    districts.education_capacity[d] = 16000;
    districts.leisure_capacity[d] = 16000;
    districts.safety_capacity[d] = 16000;
    districts.transport_capacity[d] = 16000;
    districts.green_capacity[d] = 16000;
  }
  Sim city = Sim::restore(42, 3600 * 12, a, districts);
  auto full = encode_snapshot(snapshot_of(city, 42));
  Snapshot back;
  if (full.empty() || full[4] != 18 ||
      !decode_snapshot(full.data(), full.size(), &back) ||
      back.homes != 400000 || back.jobs != 448000 ||
      back.districts.size() != 64 ||
      back.districts.state_hash() != districts.state_hash() ||
      back.state_hash != city.state_hash() ||
      back.cohorts.state_hash() != a.state_hash()) {
    std::printf("COHORT BENCH FAIL sim snapshot v18 roundtrip\n");
    return 1;
  }
  std::printf(
      "cohort bench: cohorts=%zu pop %lld -> %lld, 12 monthly steps "
      "in %.2f ms (host only), snapshot %zu bytes, sim snapshot v18 "
      "%zu bytes, hash=%016llx\n",
      a.size(), (long long)pop0, (long long)a.total_residents(), ms_a,
      snap.size(), full.size(), (unsigned long long)a.state_hash());
  return 0;
}
