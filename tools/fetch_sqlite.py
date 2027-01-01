#!/usr/bin/env python3
"""Fetch the pinned SQLite amalgamation and verify it.

Pin (docs/SAVE_DESIGN.md, docs/PROVENANCE.md): SQLite 3.55.0,
official amalgamation zip from sqlite.org. The zip itself has no
official published hash we rely on; instead sqlite3.c inside it
must match the SHA3-256 published on the official release history
page (sqlite.org/changes.html, verified 2027-01-01):
  SQLITE_SOURCE_ID 2026-12-07 14:18:39
    c63252be05c68d554991a6c822b67595ea358916c16f2c27d1c611000e56a985
  SHA3-256(sqlite3.c) =
    0ec0baba5c3f7d2a1b50193495f90d4336bf218d7d10ee29af0c7dedf16d3156
Extraction is allow-listed (sqlite3.c, sqlite3.h only) and fails
closed on any hash mismatch. Output: third_party/sqlite/.
SQLite is public domain.
"""
import hashlib
import io
import pathlib
import sys
import urllib.request
import zipfile

VERSION = "3.55.0"
URL = "https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip"
SQLITE3_C_SHA3_256 = (
    "0ec0baba5c3f7d2a1b50193495f90d4336bf218d7d10ee29af0c7dedf16d3156"
)
ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "third_party" / "sqlite"


def extract_verified(zip_bytes: bytes, out: pathlib.Path,
                     expected_sha3: str = SQLITE3_C_SHA3_256) -> None:
    with zipfile.ZipFile(io.BytesIO(zip_bytes)) as zf:
        names = {pathlib.PurePosixPath(n).name: n for n in zf.namelist()}
        for wanted in ("sqlite3.c", "sqlite3.h"):
            if wanted not in names:
                raise SystemExit(f"FAIL amalgamation missing {wanted}")
        c_bytes = zf.read(names["sqlite3.c"])
        digest = hashlib.sha3_256(c_bytes).hexdigest()
        if digest != expected_sha3:
            raise SystemExit(
                f"FAIL sqlite3.c SHA3-256 {digest} != pinned {expected_sha3}")
        h_bytes = zf.read(names["sqlite3.h"])
    out.mkdir(parents=True, exist_ok=True)
    (out / "sqlite3.c").write_bytes(c_bytes)
    (out / "sqlite3.h").write_bytes(h_bytes)
    print(f"sqlite {VERSION} verified sha3_256(sqlite3.c)={digest}")
    print(f"wrote {out}/sqlite3.c ({len(c_bytes)} B), "
          f"sqlite3.h ({len(h_bytes)} B)")


def self_test() -> int:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as zf:
        zf.writestr("sqlite-amalgamation-3550000/sqlite3.c", b"/* fake */\n")
        zf.writestr("sqlite-amalgamation-3550000/sqlite3.h", b"/* fake */\n")
        zf.writestr("sqlite-amalgamation-3550000/shell.c", b"ignored\n")
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        out = pathlib.Path(td)
        good = hashlib.sha3_256(b"/* fake */\n").hexdigest()
        extract_verified(buf.getvalue(), out, expected_sha3=good)
        assert (out / "sqlite3.c").exists()
        assert not (out / "shell.c").exists()
        try:
            extract_verified(buf.getvalue(), out, expected_sha3="0" * 64)
        except SystemExit:
            pass
        else:
            raise AssertionError("hash mismatch must fail closed")
    print("fetch_sqlite self-test OK")
    return 0


def main() -> int:
    if "--self-test" in sys.argv:
        return self_test()
    print(f"downloading {URL}")
    with urllib.request.urlopen(URL, timeout=120) as resp:
        data = resp.read()
    extract_verified(data, OUT)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
