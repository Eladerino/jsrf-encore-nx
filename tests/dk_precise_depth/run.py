"""Compile PRECISE DEPTH's arithmetic (src/nv2a_dk/dk_zrev.h) into a test of
the reversed comparisons, clears and polygon offset, the fixed-function
uniforms the renderer rewrites, the viewport flip, and the shimmer it is for
(test_main.c). Built with -ffp-contract=off so single-precision steps round
where the GPU's do. Requires GCC on PATH, including MinGW on Windows. CC, when
set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="dk_precise_depth-") as directory:
    exe = str(pathlib.Path(directory) / "dk_precise_depth.exe")
    subprocess.run(cc + ["-O2", "-std=gnu11", "-Wall", "-Wextra", "-ffp-contract=off",
                         "-Isrc/nv2a_dk", "tests/dk_precise_depth/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    try:
        run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        sys.exit("dk_precise_depth: no end in 120 s")
text = run.stdout + run.stderr
print(text, end="")
if run.returncode != 0 or "dk_precise_depth: all cases pass" not in text:
    sys.exit(f"dk_precise_depth: exit {run.returncode}")
