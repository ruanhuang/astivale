#pragma once
// Phase 1 SQLite save store: schema + generation validation logic.
// The SQLite amalgamation is not vendored yet (see
// docs/SAVE_DESIGN.md checklist), so this header holds everything
// that must be true regardless of the storage engine: the schema,
// the pragmas, and the all-or-nothing generation rule P4 proved on
// host SQLite. The engine binding lands with the vendoring unit and
// must use these constants verbatim.
#include <cstdint>

namespace astivale::save {

inline constexpr int kSaveSchemaVersion = 1;

// One DB per save slot. WAL + synchronous=FULL: a committed
// generation survives process kill / power loss (P4 harness).
inline constexpr const char* kSavePragmas[] = {
    "PRAGMA journal_mode=WAL;",
    "PRAGMA synchronous=FULL;",
    "PRAGMA foreign_keys=ON;",
};

inline constexpr const char* kSaveSchemaSql =
    "CREATE TABLE IF NOT EXISTS meta("
    "  id INTEGER PRIMARY KEY CHECK(id=1),"
    "  schema_version INTEGER NOT NULL,"
    "  generation INTEGER NOT NULL,"
    "  tick INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS chunks("
    "  morton INTEGER NOT NULL,"
    "  generation INTEGER NOT NULL,"
    "  checksum INTEGER NOT NULL,"
    "  blob BLOB NOT NULL,"
    "  PRIMARY KEY(morton, generation));"
    "CREATE INDEX IF NOT EXISTS chunks_generation"
    "  ON chunks(generation);";

// A generation is readable only when meta points at it and every
// chunk row of that generation is present with a verifying
// checksum. Anything else (torn write, unknown newer schema,
// checksum mismatch) fails closed: the caller shows an error
// screen, never a partial load.
struct GenerationInfo {
  int schema_version = 0;
  int64_t generation = -1;
  int64_t tick = -1;
  int64_t chunk_rows = 0;
  int64_t chunk_rows_checksum_ok = 0;
};

inline bool generation_readable(const GenerationInfo& g,
                                int64_t expected_chunks) {
  if (g.schema_version != kSaveSchemaVersion) return false;
  if (g.generation < 0 || g.tick < 0) return false;
  if (expected_chunks < 0) return false;
  return g.chunk_rows == expected_chunks &&
         g.chunk_rows_checksum_ok == expected_chunks;
}

}  // namespace astivale::save
