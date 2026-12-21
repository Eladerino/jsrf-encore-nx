"""Compile the B3 trio skip decision (port/hud_skip.h) and drive it
without the game.

identity: only the trio-slot node of the core's local-player
session resolves; anything else fails closed. life: a node's
life counts its calls from 1 and restarts on a new node or a
long silence. first: call 1 of a life goes through, skipping
starts at call 2. matrix: the skip needs Deck, identity and
call >= 2 together. novis: visibility is not an input to the
decision.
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
    "identity": ["identity: local only, fail closed"],
    "life": ["life: counts from 1, resets on node and gap"],
    "first": ["first: call 1 through, skip from call 2"],
    "matrix": ["matrix: deck and identity and call >= 2 only"],
    "novis": ["novis: visibility is not an input"],
}

with tempfile.TemporaryDirectory(prefix="hud_skip-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/hud_skip/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("hud_skip: all", len(cases), "cases pass")
