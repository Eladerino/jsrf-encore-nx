"""Compile and drive the pure decision pieces of Cheats batch 1 in
port/cheats.h: the stat-pair button mapping, the no-damage amount
gate, the stage-unlock type gate, the save-block latch machine, the
restart apply decision, and the position-slot record round trip
with its same-stage restore decision.

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("cheats: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="cheats-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/cheats/test_main.c", "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
