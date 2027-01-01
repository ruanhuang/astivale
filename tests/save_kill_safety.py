#!/usr/bin/env python3
"""Phase 0 P4 prototype: SQLite save kill-safety (host harness).

Question (master plan section 1.4 / 17): if the process is SIGKILLed
mid-commit while saving chunk blobs, does the last committed snapshot
always load intact?

Design under test: one SQLite DB, journal_mode=WAL,
synchronous=FULL, one transaction per snapshot generation covering
meta (generation/tick) plus every chunk row (Morton key, generation,
sha256 checksum, blob). A generation is therefore all-or-nothing.

This harness uses Python's stdlib sqlite3 (system SQLite) to validate
container semantics before vendoring the SQLite amalgamation
(public domain; see docs/PROVENANCE.md) into the native build.
It proves nothing about Android storage behaviour; that stays an
owner-gate device check.

Usage: save_kill_safety.py [--quick]
Exit 0 = every kill left a loadable, internally consistent snapshot.
"""

import hashlib
import os
import random
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time

CHUNKS = 64
BLOB_BYTES = 32 * 1024


def blob_for(generation: int, chunk_id: int) -> bytes:
    seed = (generation * 1_000_003 + chunk_id * 97) & 0xFFFFFFFF
    block = seed.to_bytes(4, "little") * 64  # 256 B pattern
    return (block * (BLOB_BYTES // len(block) + 1))[:BLOB_BYTES]


def checksum(blob: bytes) -> str:
    return hashlib.sha256(blob).hexdigest()


def connect(path: str) -> sqlite3.Connection:
    db = sqlite3.connect(path, timeout=30.0)
    db.execute("PRAGMA journal_mode=WAL")
    db.execute("PRAGMA synchronous=FULL")
    return db


def child(path: str) -> None:
    db = connect(path)
    db.executescript(
        """
        CREATE TABLE IF NOT EXISTS meta(
            key TEXT PRIMARY KEY, value INTEGER NOT NULL);
        CREATE TABLE IF NOT EXISTS chunk(
            morton INTEGER PRIMARY KEY,
            generation INTEGER NOT NULL,
            checksum TEXT NOT NULL,
            blob BLOB NOT NULL);
        """
    )
    db.commit()
    generation = 0
    while True:
        generation += 1
        db.execute("BEGIN IMMEDIATE")
        db.execute(
            "INSERT INTO meta(key, value) VALUES('generation', ?) "
            "ON CONFLICT(key) DO UPDATE SET value=excluded.value",
            (generation,),
        )
        db.execute(
            "INSERT INTO meta(key, value) VALUES('tick', ?) "
            "ON CONFLICT(key) DO UPDATE SET value=excluded.value",
            (generation * 60,),
        )
        for chunk_id in range(CHUNKS):
            blob = blob_for(generation, chunk_id)
            db.execute(
                "INSERT INTO chunk(morton, generation, checksum, blob) "
                "VALUES(?, ?, ?, ?) ON CONFLICT(morton) DO UPDATE SET "
                "generation=excluded.generation, "
                "checksum=excluded.checksum, blob=excluded.blob",
                (chunk_id, generation, checksum(blob), blob),
            )
        db.commit()
        print(generation, flush=True)


def verify(path: str) -> int:
    """Return committed generation (0 = killed before first commit)."""
    db = connect(path)
    try:
        integrity = db.execute("PRAGMA integrity_check").fetchone()[0]
        assert integrity == "ok", f"integrity_check: {integrity}"
        tables = {
            row[0]
            for row in db.execute(
                "SELECT name FROM sqlite_master WHERE type='table'"
            )
        }
        if "meta" not in tables:
            return 0
        row = db.execute(
            "SELECT value FROM meta WHERE key='generation'"
        ).fetchone()
        if row is None:
            count = db.execute("SELECT COUNT(*) FROM chunk").fetchone()[0]
            assert count == 0, f"chunks without meta generation: {count}"
            return 0
        generation = row[0]
        rows = db.execute(
            "SELECT morton, generation, checksum, blob FROM chunk"
        ).fetchall()
        assert len(rows) == CHUNKS, (
            f"gen {generation}: {len(rows)} chunks, expected {CHUNKS}"
        )
        for morton, chunk_gen, stored, blob in rows:
            assert chunk_gen == generation, (
                f"mixed generations: meta={generation} "
                f"chunk {morton}={chunk_gen}"
            )
            assert checksum(blob) == stored, f"checksum chunk {morton}"
            assert blob == blob_for(generation, morton), (
                f"blob content chunk {morton} gen {generation}"
            )
        return generation
    finally:
        db.close()


def main() -> int:
    if len(sys.argv) > 2 and sys.argv[1] == "--child":
        child(sys.argv[2])
        return 0
    quick = "--quick" in sys.argv
    iterations = 8 if quick else 30
    rng = random.Random(20270101)
    generations = []
    started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="astivale-p4-") as tmp:
        for i in range(iterations):
            path = os.path.join(tmp, f"save-{i}.db")
            proc = subprocess.Popen(
                [sys.executable, os.path.abspath(__file__), "--child", path],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            # Wait until the first generation has committed (bounded),
            # so a slow/loaded machine cannot flake the harness by
            # killing every child before its first commit; the kill
            # then lands during a later generation's commit.
            deadline = time.monotonic() + 15.0
            while time.monotonic() < deadline:
                try:
                    probe = sqlite3.connect(
                        f"file:{path}?mode=ro", uri=True, timeout=1.0)
                    try:
                        row = probe.execute(
                            "SELECT value FROM meta"
                            " WHERE key='generation'").fetchone()
                    finally:
                        probe.close()
                    if row is not None and row[0] >= 1:
                        break
                except sqlite3.Error:
                    pass
                time.sleep(0.005)
            time.sleep(rng.uniform(0.0, 0.050))
            proc.send_signal(signal.SIGKILL)
            proc.wait()
            generations.append(verify(path))
    elapsed = time.monotonic() - started
    committed = [g for g in generations if g > 0]
    print(
        f"P4 kill-safety: {iterations} SIGKILLs, all snapshots loadable; "
        f"committed generations min={min(committed, default=0)} "
        f"max={max(committed, default=0)}, "
        f"killed-before-first-commit={iterations - len(committed)}, "
        f"chunks/gen={CHUNKS} blob={BLOB_BYTES}B, {elapsed:.2f}s"
    )
    assert committed, "no iteration reached a commit; harness too slow"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
