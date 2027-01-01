#!/usr/bin/env python3
"""Module include-boundary check (master plan 19.2).

Rules: native/sim may include only astivale/core + std headers;
native/core only std headers. Android/Vulkan/JNI headers are confined
to native/platform (and later native/render, native/bridge).
Exit 1 with file:line on any violation.
"""

import pathlib
import re
import sys

FORBIDDEN_EVERYWHERE_BUT_PLATFORM = (
    "android/", "vulkan/", "jni.h", "game-activity/", "GLES",
)
RULES = {
    "native/core": ("astivale/sim/", "astivale/save/", "astivale/render/",
                    "astivale/presentation/", "astivale/bridge/"),
    "native/sim": ("astivale/save/", "astivale/render/",
                   "astivale/presentation/", "astivale/bridge/"),
}
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    violations = []
    checked = 0
    for path in sorted(root.rglob("*")):
        if path.suffix not in (".hpp", ".h", ".cpp", ".cc"):
            continue
        rel = path.relative_to(root).as_posix()
        if rel.startswith(("build/", "app/build/", "third_party/")):
            continue
        checked += 1
        forbidden = list(RULES.get("/".join(rel.split("/")[:2]), ()))
        if not rel.startswith(("native/platform/", "native/render/")):
            forbidden += FORBIDDEN_EVERYWHERE_BUT_PLATFORM
        for lineno, line in enumerate(
            path.read_text(errors="replace").splitlines(), 1
        ):
            m = INCLUDE_RE.match(line)
            if m and any(m.group(1).startswith(f) for f in forbidden):
                violations.append(f"{rel}:{lineno}: #include {m.group(1)}")
    for v in violations:
        print("BOUNDARY VIOLATION", v)
    print(f"include boundaries: {checked} files checked, "
          f"{len(violations)} violations")
    return 1 if violations else 0


if __name__ == "__main__":
    raise SystemExit(main())
