"""Compile the B1 census byte-diff core (port/hud_census.h) and
drive it without the game.

identical: two equal node-sized ranges diff empty. single: one
changed byte lists its offset. edges: the first and last byte of
the session-window shape are both found. overflow: the returned
count is the true total past the output capacity. scratch: the
B2 pixel-pass expectation, diffs confined to +0xA0..+0x104.
glyph: the Deck kit's glyph set, folding and rejection (T1).
nameindex: the trick name's table routing (T1).
Requires GCC on PATH, including MinGW on Windows.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "identical": ["identical: 0 diffs"],
    "single": ["single: 1 diff at 0x10"],
    "edges": ["edges: 2 diffs"],
    "overflow": ["overflow: total 16"],
    "scratch": ["scratch: 3 diffs"],
    "glyph": ["glyph: kit set folds"],
    "nameindex": ["nameindex: table routing"],
}

with tempfile.TemporaryDirectory(prefix="hud_census-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/hud_census/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("hud_census: all", len(cases), "cases pass")
