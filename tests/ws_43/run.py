"""Compile true wide's rules for the screens built for 4:3
(src/nv2a_dk/dk_ws_43.h) and the SetCamera caller walk of the 4:3 screen
census (port/ws_callers.h) into one test (test_main.c). Requires GCC on PATH,
including MinGW on Windows. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="ws_43-") as directory:
    exe = str(pathlib.Path(directory) / "ws_43.exe")
    subprocess.run(cc + ["-O2", "-std=gnu11", "-Wall", "-Wextra", "-Isrc/nv2a_dk", "-Iport", "-Isrc/nv2a_gl",
                         "tests/ws_43/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    try:
        run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        sys.exit("ws_43: no end in 60 s")
text = run.stdout + run.stderr
print(text, end="")
if run.returncode != 0 or "ws_43: all cases pass" not in text:
    sys.exit(f"ws_43: exit {run.returncode}")
