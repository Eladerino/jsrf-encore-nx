"""Compile true wide's stencil keep rule (src/nv2a_dk/dk_ws_keep.h) into a
test of which draws it keeps full width and where a kept draw shows against
the squeezed world (test_main.c). Requires GCC on PATH, including MinGW on
Windows. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="ws_stencil_keep-") as directory:
    exe = str(pathlib.Path(directory) / "ws_stencil_keep.exe")
    subprocess.run(cc + ["-O2", "-std=gnu11", "-Wall", "-Wextra", "-Isrc/nv2a_dk",
                         "tests/ws_stencil_keep/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    try:
        run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        sys.exit("ws_stencil_keep: no end in 60 s")
text = run.stdout + run.stderr
print(text, end="")
if run.returncode != 0 or "ws_stencil_keep: all cases pass" not in text:
    sys.exit(f"ws_stencil_keep: exit {run.returncode}")
