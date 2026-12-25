"""Compile the cross-pool shuffle draw (port/shuffle_pool.h) and
drive it without the game.

game: GAME ONLY never leaves the game's list and draws all of it.
custom: CUSTOM ONLY never leaves the folder and draws all of it.
both: BOTH lands on both sides, weighted by what each holds.
degrade: an empty scoped pool reports back instead of inventing a
pick; BOTH with an empty folder is the game's list alone.
repeat: the same seed replays the same sequence.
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
    "game": ["game: game only, the whole list drawn"],
    "custom": ["custom: custom only, the whole folder drawn"],
    "both": ["both: both sides, weighted by what each holds"],
    "degrade": ["degrade: empty pools fall back, never a dead draw"],
    "repeat": ["repeat: a seed replays exactly"],
}

with tempfile.TemporaryDirectory(prefix="shuffle_pool-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/shuffle_pool/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("shuffle_pool: all", len(cases), "cases pass")
