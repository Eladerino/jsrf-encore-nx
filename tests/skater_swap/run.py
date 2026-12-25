"""Compile changing skater anywhere (port/skater_swap.c) and drive it
without the game, one case to a run.

test_main.c lays out just enough of the game in a block of guest memory: the
object manager, a mission and its data, the player, two tags and the pause
screen. It then plays the game's part, moving the mission from state to
state as the real one does.

open: a request in the streets opens the page, on Change Player, with Save
off and the start place lent. spot: on a real change spot the game's own
page is left as it is. pick: a pick lends the place, through a reload of the
mission's data too, and gives the record back once the new skater is in
play. back: backing out leaves everything as it was. refused: the game
declining to open does too. gates: every place it must not open. wait: a
request waits for a safe moment and a released button, then gives up.
elsewhere: another mission in place of the restart is left alone. ground:
where the skater comes back is the last solid ground, not the air or a
car's roof. broken: pointers that lead nowhere are never followed.
again: two hundred changes in a row end where they began. to: a skater asked
for by number goes through the same chain with no page opened at all.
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
cases = ["open", "spot", "pick", "back", "refused", "gates", "wait",
         "elsewhere", "ground", "broken", "again", "to"]

with tempfile.TemporaryDirectory(prefix="skater_swap-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Iport", "-Isrc", "-Isrc/kernel",
                         "port/skater_swap.c", "tests/skater_swap/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name in cases:
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=20)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr[-3000:]}")
        print(f"{name}: ok")
print("skater_swap: all", len(cases), "cases pass")
