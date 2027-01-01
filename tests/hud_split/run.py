#!/usr/bin/env python3
"""Drive split screen's catches on made-up guest memory: the functions
themselves, cut out of port/recomp_manual.c, not copies.

Checked: with one player nothing here is touched, and the caller goes on as it
always has. With two to four, each piece finds its player by its window's
camera, whichever order the game draws in and whichever window is whose; what
the overlay reads is that player's; and a piece left out pops what the game's
draw would have. One that can't be read for sure is the game's, by itself: the
others stay on the cassette. The row on GAME'S OWN, Classic, a hidden HUD, the
phone's HUD row off or another pass of the draw keep all of it the game's. The
game's speed is never touched. How far each has got is taken only with the
cassette up. Three or four, or two stacked, step aside for words across the
screen, and it is all gone a moment after the draws stop.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text()
cc = shlex.split(os.environ.get("CC", "gcc"))
start, end = "/* ---- Split screen ----", "static void hud_caught(int piece)\n{"
if src.count(start) != 1 or src.count(end) != 1:
    raise SystemExit("hud_split: the catches are not where they were in port/recomp_manual.c")
body = src[src.index(start):src.index(end)]
weak = "__attribute__((weak)) int dk_menu_split_hud(void) { return 0; }"        # the test has its own
if weak not in body:
    raise SystemExit("hud_split: the menu's row is not asked where it was")
body = body.replace(weak, "")
for hook in ("if (hud_split_piece(piece, node, id, now)) return;", "hud_split_side(PX_JET) ||", "hud_split_side(PX_PLACE) ||",
             "hud_split_side(PX_LAP) ||", "return hud_hook_line;", "return hud_hook_line2;"):
    if src.count(hook) != 1:
        raise SystemExit("hud_split: not joined up: " + hook)
with tempfile.TemporaryDirectory(prefix="hud_split-") as d:
    d = pathlib.Path(d)
    (d / "split.h").write_text(body)
    exe = str(d / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(d), "-Iport",
                         "tests/hud_split/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=20)
    print((run.stdout + run.stderr).strip())
    if run.returncode or "all hold" not in run.stdout:
        raise SystemExit("hud_split: FAIL")
