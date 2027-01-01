#!/usr/bin/env python3
"""Verify an APK carries arm64 native libs aligned for 16 KB pages.

Checks, per master plan section on 16 KB pages:
  * lib/arm64-v8a/libastivale.so is present;
  * every PT_LOAD segment of every bundled .so has p_align >= 16384;
  * the .so entries start at a 16384-aligned offset inside the APK
    (the zipalign -P 16 property, checked without build-tools).
Exits non-zero on any failure. Stdlib only.
"""
import struct
import sys
import zipfile

PAGE = 16384


def elf_load_aligns(data: bytes):
    if data[:4] != b"\x7fELF" or data[4] != 2:  # ELF64 only (arm64)
        raise ValueError("not an ELF64 file")
    e_phoff = struct.unpack_from("<Q", data, 32)[0]
    e_phentsize = struct.unpack_from("<H", data, 54)[0]
    e_phnum = struct.unpack_from("<H", data, 56)[0]
    aligns = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type = struct.unpack_from("<I", data, off)[0]
        if p_type == 1:  # PT_LOAD
            aligns.append(struct.unpack_from("<Q", data, off + 48)[0])
    return aligns


def main() -> int:
    apk = sys.argv[1]
    failures = []
    with zipfile.ZipFile(apk) as zf:
        names = zf.namelist()
        if "lib/arm64-v8a/libastivale.so" not in names:
            failures.append("lib/arm64-v8a/libastivale.so missing from APK")
        for info in zf.infolist():
            if not info.filename.endswith(".so"):
                continue
            data = zf.read(info.filename)
            try:
                aligns = elf_load_aligns(data)
            except ValueError as exc:
                failures.append(f"{info.filename}: {exc}")
                continue
            bad = [a for a in aligns if a < PAGE]
            if bad:
                failures.append(
                    f"{info.filename}: PT_LOAD align {bad} < {PAGE}")
            # Local header: 30 bytes + name + extra; data must be aligned.
            with open(apk, "rb") as fh:
                fh.seek(info.header_offset)
                header = fh.read(30)
            name_len, extra_len = struct.unpack_from("<HH", header, 26)
            data_offset = info.header_offset + 30 + name_len + extra_len
            if info.compress_type == zipfile.ZIP_STORED and \
                    data_offset % PAGE != 0:
                failures.append(
                    f"{info.filename}: stored at offset {data_offset}, "
                    f"not {PAGE}-aligned")
            print(f"{info.filename}: PT_LOAD aligns={aligns} "
                  f"data_offset={data_offset}")
    if failures:
        for failure in failures:
            print(f"FAIL: {failure}", file=sys.stderr)
        return 1
    print("16 KB alignment check PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
