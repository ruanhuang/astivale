#!/usr/bin/env python3
"""Save at 60k ticks, load + continue 40k, hash must equal a straight
100k run. Also: corrupted save must exit nonzero."""
import pathlib
import re
import subprocess
import sys
import tempfile

exe = sys.argv[1]

def run(*args):
    r = subprocess.run([exe, *args], capture_output=True, text=True)
    return r

def hash_of(out):
    m = re.search(r"hash=([0-9a-f]{16})", out)
    assert m, out
    return m.group(1)

with tempfile.TemporaryDirectory() as td:
    save = str(pathlib.Path(td) / "save.bin")
    straight = run("--seed=42", "--ticks=100000")
    assert straight.returncode == 0, straight.stderr
    part = run("--seed=42", "--ticks=60000", f"--save={save}")
    assert part.returncode == 0, part.stderr
    resumed = run(f"--load={save}", "--ticks=40000")
    assert resumed.returncode == 0, resumed.stderr
    assert hash_of(resumed.stdout) == hash_of(straight.stdout), (
        resumed.stdout, straight.stdout)
    data = bytearray(pathlib.Path(save).read_bytes())
    data[-1] ^= 0xFF
    pathlib.Path(save).write_bytes(data)
    bad = run(f"--load={save}", "--ticks=1")
    assert bad.returncode != 0
print("HEADLESS SAVE ROUNDTRIP PASSED")
