"""Compile the Deck headline's streak total (port/hud_streak.h) and drive
it without the game.

railtorail: grinding onto a second and third rail, where the game starts
the window's total over, carries what each rail reached, so the headline
keeps adding up until the game's own count case ends the combo. carryon:
a game that keeps the total running is shown as it is, never carried.
dip: a fade dip or a gap between rails is not the end of a combo. next:
after the game ends a combo, the next starts from its own total. quick:
a new combo that starts while the last is fading out starts fresh.
gone: a combo that ends after the game has taken its window away (SHUFFLE:
COMBO keeps one that long) leaves nothing for the next. without: what the
headline shows of such a combo, while it lasts and as it ends.
nocase: with no count case ever seen, the old reading stands (finished
on the fade, no carry).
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
    "railtorail": ["railtorail: segments carry through one combo"],
    "carryon": ["carryon: a running total is shown as it is"],
    "dip": ["dip: a fade dip or a gap inside a combo is not its end"],
    "next": ["next: the next combo starts from its own total"],
    "quick": ["quick: a new combo during the fade starts fresh"],
    "gone": ["gone: a combo that ends without its window is over"],
    "without": ["without: a combo outlives its window"],
    "nocase": ["nocase: without an end signal the old reading stands"],
}

with tempfile.TemporaryDirectory(prefix="hud_streak-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/hud_streak/test_main.c", "-o", exe],
                   cwd=root, check=True)
    failed = 0
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        ok = run.returncode == 0 and all(l in run.stdout for l in logs)
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + run.stderr.strip()))
        failed += not ok
    raise SystemExit(1 if failed else 0)
