# SQLite amalgamation (fetched, never committed)

`sqlite3.c` / `sqlite3.h` (SQLite 3.55.0, public domain) are
fetched into this directory by `tools/fetch_sqlite.py` in CI and
verified against the pinned SHA3-256 in docs/SAVE_DESIGN.md.
Do not commit/push the amalgamation itself: it is ~9 MB and the
push tool re-uploads the full tree every session. Local builds
without it simply skip the SQLite targets (CMake status note).
