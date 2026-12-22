"""Build tests/draw_sort/test_main.c with port/draw_sort.h and run it.

The host sort must leave guest memory byte for byte as a model of the
game's own four radix passes leaves it, on random lists, ties and edge
sizes, and must touch nothing when the list cannot be trusted.
Requires GCC on PATH, including MinGW on Windows. CC, when set, is the
compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="draw_sort-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Iport",
                         "tests/draw_sort/test_main.c", "-o", exe],
                   cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    print(run.stdout.strip())
    if run.returncode != 0 or "draw_sort: all cases pass" not in run.stdout:
        raise SystemExit(f"draw_sort: exit {run.returncode}\n{run.stderr}")
