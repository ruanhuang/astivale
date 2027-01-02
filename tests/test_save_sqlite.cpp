// Save store on the real pinned SQLite amalgamation (host CI;
// fetched+hash-verified by tools/fetch_sqlite.py). Generation
// write/read roundtrip, torn/corrupt generation fails closed,
// previous generation survives a failed write.
// Tests must keep assert() live even in Release: many
// asserts carry side-effecting setup calls (place/reserve/
// push_tool/add_segment) that later checks depend on;
// under NDEBUG they vanished and Release silently tested
// a different scenario (found 2027-01-02, road_reading).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "astivale/save/sqlite_store.hpp"

using namespace astivale::save;

static std::vector<ChunkRow> make_chunks(int n, uint8_t fill) {
  std::vector<ChunkRow> rows;
  for (int i = 0; i < n; ++i)
    rows.push_back({i * 7, std::vector<uint8_t>(64, fill + i)});
  return rows;
}

int main() {
  auto dir = std::filesystem::temp_directory_path() / "astivale_save_test";
  std::filesystem::create_directories(dir);
  std::string path = (dir / "slot.db").string();
  std::filesystem::remove(path);
  std::filesystem::remove(path + "-wal");
  std::filesystem::remove(path + "-shm");

  SqliteStore store;
  assert(store.open(path));
  // Empty DB: no meta -> fail closed, never a partial load.
  GenerationInfo info;
  std::vector<ChunkRow> out;
  assert(!store.read_generation(0, &info, &out));
  assert(store.latest_generation() == -1);  // fresh slot

  assert(store.write_generation(1, 1000, make_chunks(12, 3)));
  assert(store.read_generation(12, &info, &out));
  assert(info.generation == 1 && info.tick == 1000);
  assert(out.size() == 12 && out[0].morton == 0 && out[11].morton == 77);
  assert(!store.read_generation(11, &info, &out));  // wrong count

  assert(store.write_generation(2, 2000, make_chunks(12, 9)));
  assert(store.read_generation(12, &info, &out));
  assert(info.generation == 2 && out[0].blob[0] == 9);
  assert(store.latest_generation() == 2);
  // Bounded generations (ADR 0014 slice 3): keep newest 2 of
  // generations 1..4, older chunk rows deleted, latest still
  // readable; keep < 1 fails closed.
  assert(store.write_generation(3, 3000, make_chunks(12, 21)));
  assert(store.write_generation(4, 4000, make_chunks(12, 33)));
  assert(!store.prune_generations(0));
  assert(store.prune_generations(2));
  assert(store.read_generation(12, &info, &out));
  assert(info.generation == 4 && out[0].blob[0] == 33);
  store.close();
  {
    sqlite3* raw2 = nullptr;
    assert(sqlite3_open(path.c_str(), &raw2) == SQLITE_OK);
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(
               raw2,
               "SELECT COUNT(DISTINCT generation), MIN(generation)"
               " FROM chunks;",
               -1, &stmt, nullptr) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int64(stmt, 0) == 2);
    assert(sqlite3_column_int64(stmt, 1) == 3);
    sqlite3_finalize(stmt);
    sqlite3_close(raw2);
  }
  assert(store.open(path));

  // Corrupt one chunk blob behind the store's back: checksum must
  // catch it and read must fail closed.
  sqlite3* raw = nullptr;
  assert(sqlite3_open(path.c_str(), &raw) == SQLITE_OK);
  char* err = nullptr;
  assert(sqlite3_exec(raw,
                      "UPDATE chunks SET blob=zeroblob(64)"
                      " WHERE generation=4 AND morton=0;",
                      nullptr, nullptr, &err) == SQLITE_OK);
  sqlite3_close(raw);

  assert(store.open(path));
  assert(!store.read_generation(12, &info, &out));
  assert(info.chunk_rows == 12 && info.chunk_rows_checksum_ok == 11);
  // Meta survives chunk corruption: shell can tell corrupt
  // save (generation 4) from no save (ADR 0014 slice 2).
  assert(store.latest_generation() == 4);
  // ADR 0024 slice 1: clear_all empties the slot in one
  // transaction; a fresh generation 1 is writable and
  // readable afterwards, and clearing an empty store
  // still succeeds.
  assert(store.clear_all());
  assert(store.latest_generation() == -1);
  assert(!store.read_generation(12, &info, &out));
  assert(store.write_generation(1, 100, make_chunks(12, 5)));
  assert(store.read_generation(12, &info, &out));
  assert(info.generation == 1 && out[0].blob[0] == 5);
  assert(store.clear_all());
  assert(store.clear_all());  // empty store: still ok
  assert(store.latest_generation() == -1);
  store.close();
  assert(!store.clear_all());  // closed: fail closed
  std::printf("save sqlite OK (sqlite %s)\n", sqlite3_libversion());
  return 0;
}
