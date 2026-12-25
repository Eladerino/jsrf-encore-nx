"""Compile the plain menus' game half (port/widescreen_menus.c) and
drive it on synthetic guest memory (test_main.c): the side fill's
conditions and the moving rectangles' finder. The marks are recorded
by a stub ws_inject_mark. Requires GCC on PATH; CC, when set, is the
compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="wide-plain-") as directory:
    exe = str(pathlib.Path(directory) / "wide_plain.exe")
    subprocess.run(cc + ["-O2", "-std=gnu11", "-Wall", "-Wextra", "-Isrc/nv2a_gl", "-Iport",
                         "tests/wide_plain/test_main.c", "port/widescreen_menus.c",
                         "src/nv2a_gl/nv2a_wide.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    try:
        run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        sys.exit("wide_plain: no end in 60 s")
text = run.stdout + run.stderr
print(text, end="")
if run.returncode != 0 or "wide_plain: all cases pass" not in text:
    sys.exit(f"wide_plain: exit {run.returncode}")
