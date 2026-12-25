"""Compile the widescreen menus maths (src/nv2a_gl/nv2a_wide.c) and
drive it without the game: the marks round trip through the codec,
and the placements at 16:9 and 21:9, including the deko3d (k, a)
table checked against the GL result for the same input.

Requires GCC on PATH. CC, when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="wide-menus-") as directory:
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Isrc/nv2a_gl",
                         "tests/wide_menus/test_main.c",
                         "src/nv2a_gl/nv2a_wide.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=10)
    print(run.stdout.strip())
    if run.returncode != 0:
        raise SystemExit(f"wide_menus: exit {run.returncode}\n{run.stderr}")
