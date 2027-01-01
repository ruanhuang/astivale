#!/usr/bin/env python3
"""SIGKILL the C++ save writer mid-generation; DB must stay readable."""
import pathlib
import signal
import subprocess
import sys
import tempfile
import time

binary = sys.argv[1]
rounds = 5 if "--quick" in sys.argv else 20
for r in range(rounds):
    with tempfile.TemporaryDirectory() as td:
        db = str(pathlib.Path(td) / "slot.db")
        proc = subprocess.Popen([binary, "write", db],
                                stdout=subprocess.PIPE, text=True)
        # Wait for first committed generation, then kill mid-stream.
        assert proc.stdout.readline().startswith("gen 1")
        time.sleep(0.02 + (r % 5) * 0.02)
        proc.send_signal(signal.SIGKILL)
        proc.wait()
        check = subprocess.run([binary, "check", db],
                               capture_output=True, text=True)
        print(f"round {r}: {check.stdout.strip()}")
        assert check.returncode == 0, check.stdout + check.stderr
print(f"save sqlite kill-safety OK ({rounds} SIGKILLs)")
