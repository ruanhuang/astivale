// Save store schema/generation rules (engine binding pending
// SQLite vendoring; these rules must hold for any engine).
#include <cassert>
#include <cstring>
#include "astivale/save/store.hpp"

using namespace astivale::save;

int main() {
  GenerationInfo good{kSaveSchemaVersion, 3, 1000, 12, 12};
  assert(generation_readable(good, 12));
  assert(generation_readable(good, 12) && !generation_readable(good, 11));

  GenerationInfo torn = good;
  torn.chunk_rows = 11;  // kill mid-generation: rows missing
  assert(!generation_readable(torn, 12));

  GenerationInfo corrupt = good;
  corrupt.chunk_rows_checksum_ok = 11;
  assert(!generation_readable(corrupt, 12));

  GenerationInfo newer = good;
  newer.schema_version = kSaveSchemaVersion + 1;
  assert(!generation_readable(newer, 12));

  GenerationInfo empty{};
  assert(!generation_readable(empty, 0));

  // Schema carries the P4 shape: meta + per-chunk rows keyed by
  // (morton, generation) with checksum.
  assert(std::strstr(kSaveSchemaSql, "PRIMARY KEY(morton, generation)"));
  assert(std::strstr(kSaveSchemaSql, "checksum INTEGER NOT NULL"));
  bool wal = false, full = false;
  for (const char* p : kSavePragmas) {
    wal |= std::strstr(p, "journal_mode=WAL") != nullptr;
    full |= std::strstr(p, "synchronous=FULL") != nullptr;
  }
  assert(wal && full);
  return 0;
}
