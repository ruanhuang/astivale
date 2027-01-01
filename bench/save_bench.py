#!/usr/bin/env python3
"""Phase 0 P4 measurement: snapshot size/time for a 1M-resident city.

Plan section 17.6 estimates raw components (buildings ~1.9 MB, roads
~1 MB, districts ~0.9 MB, hourly flows ~1.1 MB, chunk deltas a few MB)
and <10 MB total after compression. This bench writes one snapshot
generation in the P4 schema (meta + chunk blobs, zlib-compressed,
sha256 per blob, WAL + synchronous=FULL) with synthetic data of
similar raw volume and partial entropy, then measures commit time,
DB size, and verified load time. Host numbers only; device storage
behaviour is an owner-gate check. zstd replaces zlib in production
(BSD, provenance before vendoring); zlib is the stdlib stand-in.
"""

import hashlib
import os
import random
import sqlite3
import tempfile
import time
import zlib

# (name, raw bytes) per plan 17.6, chunk deltas assumed 4 MB.
COMPONENTS = [
    ("buildings", 1_900_000),
    ("roads", 1_000_000),
    ("districts", 900_000),
    ("flows", 1_100_000),
    ("chunk_deltas", 4_000_000),
]
CHUNK_RAW = 64 * 1024


def synth(rng: random.Random, n: int) -> bytes:
    # Structured records: mostly small ints with repetition, some noise,
    # so compression ratio is neither trivial nor worst-case.
    out = bytearray()
    while len(out) < n:
        base = rng.randrange(256)
        out += bytes([base]) * rng.randrange(8, 64)
        out += rng.randbytes(rng.randrange(4, 32))
    return bytes(out[:n])


def main() -> int:
    rng = random.Random(20270101)
    blobs = []  # (morton, raw_len, compressed)
    raw_total = 0
    for _name, size in COMPONENTS:
        data = synth(rng, size)
        raw_total += len(data)
        for off in range(0, len(data), CHUNK_RAW):
            part = data[off:off + CHUNK_RAW]
            blobs.append((len(blobs), len(part), zlib.compress(part, 6)))
    comp_total = sum(len(b[2]) for b in blobs)

    with tempfile.TemporaryDirectory(prefix="astivale-p4bench-") as tmp:
        path = os.path.join(tmp, "save.db")
        db = sqlite3.connect(path)
        db.execute("PRAGMA journal_mode=WAL")
        db.execute("PRAGMA synchronous=FULL")
        db.executescript(
            "CREATE TABLE meta(key TEXT PRIMARY KEY, value INTEGER);"
            "CREATE TABLE chunk(morton INTEGER PRIMARY KEY,"
            " generation INTEGER, checksum TEXT, blob BLOB);"
        )
        db.commit()
        t0 = time.monotonic()
        db.execute("BEGIN IMMEDIATE")
        db.execute("INSERT INTO meta VALUES('generation', 1)")
        db.execute("INSERT INTO meta VALUES('tick', 3600)")
        for morton, _raw, comp in blobs:
            db.execute(
                "INSERT INTO chunk VALUES(?, 1, ?, ?)",
                (morton, hashlib.sha256(comp).hexdigest(), comp),
            )
        db.commit()
        commit_s = time.monotonic() - t0
        db.execute("PRAGMA wal_checkpoint(TRUNCATE)")
        db_size = os.path.getsize(path)

        t0 = time.monotonic()
        rows = db.execute(
            "SELECT checksum, blob FROM chunk ORDER BY morton"
        ).fetchall()
        loaded = 0
        for stored, comp in rows:
            assert hashlib.sha256(comp).hexdigest() == stored
            loaded += len(zlib.decompress(comp))
        load_s = time.monotonic() - t0
        db.close()
        assert loaded == raw_total

    print(
        f"P4 save bench (1M-city estimate): raw={raw_total} B "
        f"compressed={comp_total} B ratio={comp_total / raw_total:.3f} "
        f"chunks={len(blobs)} db={db_size} B "
        f"commit={commit_s * 1000:.1f} ms load+verify={load_s * 1000:.1f} ms"
    )
    assert db_size < 10 * 1024 * 1024, "plan budget: snapshot < 10 MB"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
