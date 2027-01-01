#!/usr/bin/env python3
"""SPIR-V binary -> C++ uint32 array header. Name is camel-cased:
k + instanced_vert -> kInstancedVertSpv (caller appends Spv via name
argument already containing it, see CMakeLists)."""
import pathlib
import struct
import sys


def main() -> int:
    src, dst, name = sys.argv[1], sys.argv[2], sys.argv[3]
    data = pathlib.Path(src).read_bytes()
    if len(data) % 4 or data[:4] != bytes([3, 2, 35, 7]):
        print(f"not SPIR-V: {src}")
        return 1
    words = struct.unpack(f"<{len(data) // 4}I", data)
    symbol = "k" + "".join(w.capitalize() for w in name.split("_")) + "Spv"
    lines = [f"// Generated from {pathlib.Path(src).name}; do not edit.",
             "#pragma once", "#include <cstdint>",
             f"static const uint32_t {symbol}[] = {{"]
    for i in range(0, len(words), 8):
        lines.append("    " + ", ".join(f"0x{w:08x}u" for w in words[i:i + 8]) + ",")
    lines.append("};")
    pathlib.Path(dst).write_text("\n".join(lines) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
