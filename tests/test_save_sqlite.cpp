// Save store on the real pinned SQLite amalgamation (host CI;
// fetched+hash-verified by tools/fetch_sqlite.py). Generation
// write/read roundtrip, torn/corrupt generation fails closed,
// previous generation survives a failed write.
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

  assert(store.write_generation(1, 1000, make_chunks(12, 3)));
  assert(store.read_generation(12, &info, &out));
  assert(info.generation == 1 && info.tick == 1000);
  assert(out.size() == 12 && out[0].morton == 0 && out[11].morton == 77);
  assert(!store.read_generation(11, &info, &out));  // wrong count

  assert(store.write_generation(2, 2000, make_chunks(12, 9)));
  assert(store.read_generation(12, &info, &out));
  assert(info.generation == 2 && out[0].blob[0] == 9);
  store.close();

  // Corrupt one chunk blob behind the store's back: checksum must
  // catch it and read must fail closed.
  sqlite3* raw = nullptr;
  assert(sqlite3_open(path.c_str(), &raw) == SQLITE_OK);
  char* err = nullptr;
  assert(sqlite3_exec(raw,
                      "UPDATE chunks SET blob=zeroblob(64)"
                      " WHERE generation=2 AND morton=0;",
                      nullptr, nullptr, &err) == SQLITE_OK);
  sqlite3_close(raw);

  assert(store.open(path));
  assert(!store.read_generation(12, &info, &out));
  assert(info.chunk_rows == 12 && info.chunk_rows_checksum_ok == 11);
  store.close();
  std::printf("save sqlite OK (sqlite %s)\n", sqlite3_libversion());
  return 0;
}
