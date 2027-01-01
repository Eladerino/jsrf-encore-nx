"""Compile the combo's total (port/hud_streak.h) and drive it without the
game, against a made-up skater that keeps the game's own books.

rails: every rail counts, whether its first trick pays less, the same or
more than the last rail did. miss: a missed trick starts the combo over, as
it does in the game. next: a combo soon after another is its own. grind: a
combo lasts through a grind with no trick in it, and through a pause. area:
one lost to a new area isn't shown there. other: one player's combo, and
numbers that can't be right. shows: what is up when, and how strongly.
random: a million steps of anything, held against the books.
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
    "rails": ["rails: every rail counts"],
    "miss": ["miss: a missed trick starts the combo over"],
    "next": ["next: a combo soon after another is its own"],
    "grind": ["grind: a combo lasts as long as the game's"],
    "area": ["area: one lost to a new area isn't shown there"],
    "other": ["other: one player's, and bad numbers"],
    "shows": ["shows: up while it runs, and long enough to read after"],
    "random": ["random: a million steps, the game's own total"],
}

with tempfile.TemporaryDirectory(prefix="hud_streak-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/hud_streak/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    failed = 0
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        ok = run.returncode == 0 and all(l in run.stdout for l in logs)
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + run.stderr.strip()))
        failed += not ok
    raise SystemExit(1 if failed else 0)
