"""Compile the Deck HUD kit (src/nv2a_dk/dk_hudkit.c) and drive its
score block without the game.

running: a live combo's strip (base, multiplier, accumulated) at full
alpha under the streak-total headline. x16: the multiplier's second
digit widens the strip instead of truncating. hold: a slide holding the
combo (SHUFFLE: COMBO) runs the strip on past its numbers, by what is
left of it, and the numbers stay put. finished: the strip is
gone and the headline alone is the finished total, its alpha
following the trio fade. tricks: the trick count is its own flag and
draws only when set. nopublish: with no score published (the core
live alone, or the trio window gone) the block draws nothing -- no
standing plate.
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
    "running": ["running: strip to", "alpha 255"],
    "x16": ["x16: strip"],
    "hold": ["hold: strip"],
    "finished": ["finished: headline only"],
    "tricks": ["tricks:"],
    "nopublish": ["nopublish: nothing drawn"],
}

with tempfile.TemporaryDirectory(prefix="hud_score_trick-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Isrc/nv2a_dk",
                         "src/nv2a_dk/dk_hudkit.c",
                         "tests/hud_score_trick/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("hud_score_trick: all", len(cases), "cases pass")
