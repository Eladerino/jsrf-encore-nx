"""The pad's side of the Encore phone (port/phone_pad.h): which directions
it keeps from the game and when, and the presses it passes on.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="phone_pad-") as d:
    exe = str(pathlib.Path(d) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-O1", "-Wall", "-Wextra", "-Iport", "tests/phone_pad/test_main.c", "-o", exe], cwd=root, check=True)
    raise SystemExit(subprocess.run([exe], timeout=60).returncode)
