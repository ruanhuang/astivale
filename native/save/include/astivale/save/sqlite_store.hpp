#pragma once
// SQLite binding for the save store (store.hpp rules verbatim).
// Requires the pinned amalgamation (tools/fetch_sqlite.py); only
// compiled where sqlite3.h is available (host CI first, Android
// when the APK-size unit lands). One DB per slot, WAL +
// synchronous=FULL, one transaction per generation: meta and all
// chunk rows commit together or not at all (P4 kill-safety shape).
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "astivale/save/store.hpp"
#include "sqlite3.h"

namespace astivale::save {

inline uint64_t chunk_checksum(const uint8_t* data, size_t size) {
  uint64_t h = 1469598103934665603ULL;  // FNV-1a 64
  for (size_t i = 0; i < size; ++i) {
    h ^= data[i];
    h *= 1099511628211ULL;
  }
  return h;
}

struct ChunkRow {
  int64_t morton = 0;
  std::vector<uint8_t> blob;
};

class SqliteStore {
 public:
  SqliteStore() = default;
  ~SqliteStore() { close(); }
  SqliteStore(const SqliteStore&) = delete;
  SqliteStore& operator=(const SqliteStore&) = delete;

  bool open(const std::string& path) {
    close();
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) return false;
    for (const char* pragma : kSavePragmas)
      if (!exec(pragma)) return false;
    return exec(kSaveSchemaSql);
  }

  void close() {
    if (db_) sqlite3_close(db_);
    db_ = nullptr;
  }

  // All-or-nothing: any failure rolls the whole generation back,
  // leaving the previous committed generation readable.
  bool write_generation(int64_t generation, int64_t tick,
                        const std::vector<ChunkRow>& chunks) {
    if (!db_ || generation < 0 || tick < 0) return false;
    if (!exec("BEGIN IMMEDIATE;")) return false;
    bool ok = true;
    sqlite3_stmt* stmt = nullptr;
    ok = prepare("INSERT OR REPLACE INTO chunks"
                 "(morton,generation,checksum,blob) VALUES(?,?,?,?);",
                 &stmt);
    for (const ChunkRow& c : chunks) {
      if (!ok) break;
      uint64_t sum = chunk_checksum(c.blob.data(), c.blob.size());
      sqlite3_bind_int64(stmt, 1, c.morton);
      sqlite3_bind_int64(stmt, 2, generation);
      sqlite3_bind_int64(stmt, 3, static_cast<int64_t>(sum));
      sqlite3_bind_blob(stmt, 4, c.blob.data(),
                        static_cast<int>(c.blob.size()),
                        SQLITE_TRANSIENT);
      ok = sqlite3_step(stmt) == SQLITE_DONE;
      sqlite3_reset(stmt);
      sqlite3_clear_bindings(stmt);
    }
    sqlite3_finalize(stmt);
    if (ok) {
      ok = prepare("INSERT OR REPLACE INTO meta"
                   "(id,schema_version,generation,tick) VALUES(1,?,?,?);",
                   &stmt);
      if (ok) {
        sqlite3_bind_int(stmt, 1, kSaveSchemaVersion);
        sqlite3_bind_int64(stmt, 2, generation);
        sqlite3_bind_int64(stmt, 3, tick);
        ok = sqlite3_step(stmt) == SQLITE_DONE;
      }
      sqlite3_finalize(stmt);
    }
    return exec(ok ? "COMMIT;" : "ROLLBACK;") && ok;
  }

  // Latest committed generation, or -1 when no meta row exists
  // (fresh slot) or the DB is closed/unreadable. Lets the shell
  // tell "no save yet" apart from "save exists but corrupt"
  // (ADR 0014 slice 2) without reading chunk blobs.
  int64_t latest_generation() {
    if (!db_) return -1;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare("SELECT generation FROM meta WHERE id=1;", &stmt))
      return -1;
    int64_t gen = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW)
      gen = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return gen;
  }

  // ADR 0014 slice 3 (bounded generations): delete chunk rows
  // older than the newest `keep` generations so a long-lived
  // city.db cannot grow without bound. Meta (latest) is never
  // touched; keep < 1 fails closed and deletes nothing. The
  // previous generation survives keep >= 2 for fallback.
  bool prune_generations(int64_t keep) {
    if (!db_ || keep < 1) return false;
    const int64_t latest = latest_generation();
    if (latest < 0) return true;  // nothing saved yet
    sqlite3_stmt* stmt = nullptr;
    if (!prepare("DELETE FROM chunks WHERE generation <= ?;",
                 &stmt))
      return false;
    sqlite3_bind_int64(stmt, 1, latest - keep);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
  }

  // ADR 0024 slice 1 (new-city reset): delete meta + all
  // chunk rows in one transaction. After success
  // latest_generation() == -1 and load-or-found founds a
  // fresh city; any SQL error rolls back so the old city
  // stays readable. Clearing an empty store succeeds;
  // a closed store fails closed.
  bool clear_all() {
    if (!db_) return false;
    if (!exec("BEGIN IMMEDIATE;")) return false;
    const bool ok = exec("DELETE FROM chunks;") &&
                    exec("DELETE FROM meta;");
    return exec(ok ? "COMMIT;" : "ROLLBACK;") && ok;
  }

  // Fail closed: returns false unless meta + every expected chunk
  // row of that generation verifies (generation_readable).
  bool read_generation(int64_t expected_chunks,
                       GenerationInfo* info_out,
                       std::vector<ChunkRow>* chunks_out) {
    if (!db_) return false;
    GenerationInfo info;
    sqlite3_stmt* stmt = nullptr;
    if (!prepare("SELECT schema_version,generation,tick FROM meta"
                 " WHERE id=1;", &stmt))
      return false;
    bool have_meta = sqlite3_step(stmt) == SQLITE_ROW;
    if (have_meta) {
      info.schema_version = sqlite3_column_int(stmt, 0);
      info.generation = sqlite3_column_int64(stmt, 1);
      info.tick = sqlite3_column_int64(stmt, 2);
    }
    sqlite3_finalize(stmt);
    if (!have_meta) return false;

    std::vector<ChunkRow> chunks;
    if (!prepare("SELECT morton,checksum,blob FROM chunks"
                 " WHERE generation=? ORDER BY morton;", &stmt))
      return false;
    sqlite3_bind_int64(stmt, 1, info.generation);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      ChunkRow row;
      row.morton = sqlite3_column_int64(stmt, 0);
      uint64_t stored =
          static_cast<uint64_t>(sqlite3_column_int64(stmt, 1));
      const uint8_t* blob =
          static_cast<const uint8_t*>(sqlite3_column_blob(stmt, 2));
      int bytes = sqlite3_column_bytes(stmt, 2);
      if (bytes > 0) row.blob.assign(blob, blob + bytes);
      ++info.chunk_rows;
      if (chunk_checksum(row.blob.data(), row.blob.size()) == stored)
        ++info.chunk_rows_checksum_ok;
      chunks.push_back(std::move(row));
    }
    sqlite3_finalize(stmt);
    if (info_out) *info_out = info;
    if (!generation_readable(info, expected_chunks)) return false;
    if (chunks_out) *chunks_out = std::move(chunks);
    return true;
  }

 private:
  bool exec(const char* sql) {
    char* err = nullptr;
    bool ok = sqlite3_exec(db_, sql, nullptr, nullptr, &err) == SQLITE_OK;
    if (err) sqlite3_free(err);
    return ok;
  }
  bool prepare(const char* sql, sqlite3_stmt** stmt) {
    return sqlite3_prepare_v2(db_, sql, -1, stmt, nullptr) == SQLITE_OK;
  }
  sqlite3* db_ = nullptr;
};

}  // namespace astivale::save
