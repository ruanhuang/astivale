// Kill-safety on the real pinned SQLite (P4 shape, C++ binding):
// writer commits generations in a loop; driver SIGKILLs it
// mid-write; checker must always find a readable generation
// (all-or-nothing), never a torn one.
// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "astivale/save/sqlite_store.hpp"

using namespace astivale::save;

static std::vector<ChunkRow> chunks_for(int64_t gen) {
  std::vector<ChunkRow> rows;
  for (int i = 0; i < 12; ++i)
    rows.push_back({i * 7, std::vector<uint8_t>(4096, (uint8_t)gen)});
  return rows;
}

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  std::string mode = argv[1], path = argv[2];
  SqliteStore store;
  if (!store.open(path)) return 3;
  if (mode == "write") {
    for (int64_t gen = 1;; ++gen) {
      if (!store.write_generation(gen, gen * 100, chunks_for(gen)))
        return 4;
      std::printf("gen %lld\n", (long long)gen);
      std::fflush(stdout);
    }
  }
  if (mode == "check") {
    GenerationInfo info;
    std::vector<ChunkRow> out;
    if (!store.read_generation(12, &info, &out)) {
      std::printf("FAIL torn/unreadable generation rows=%lld ok=%lld\n",
                  (long long)info.chunk_rows,
                  (long long)info.chunk_rows_checksum_ok);
      return 1;
    }
    std::printf("readable generation=%lld tick=%lld\n",
                (long long)info.generation, (long long)info.tick);
    return 0;
  }
  return 2;
}
