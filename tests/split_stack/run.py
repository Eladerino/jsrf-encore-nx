#!/usr/bin/env python3
"""Drive stacked split screen on made-up guest memory: the functions
themselves, cut out of port/recomp_manual.c, not copies, with the game's own
sums for its projection, its culling and where a marker goes beside them.

Checked: the row swaps all of the game's places for two players or none, puts
back just what was there, does the same after the game starts over, and leaves
a layout it doesn't know alone for good. Only a camera for a stacked part of
two players is touched: its picture keeps its shape, shows the skater head to
foot and is culled to what is seen; a sprite is as big as in one of four parts,
inside its own; and the next part sets the camera from the game's own angle. A
boost's square picture comes out the shape of the part. A marker lands where
the thing it marks is, in either part. Side by side, one, three and four
players, a cutscene's own half screens: nothing changes.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text()
cc = shlex.split(os.environ.get("CC", "gcc"))
start, end = "/* ---- Split screen, stacked ----", "/* ---- Split screen ----"
if src.count(start) != 1 or src.count(end) != 1:
    raise SystemExit("split_stack: it is not where it was in port/recomp_manual.c")
body = src[src.index(start):src.index(end)]
weak = "__attribute__((weak)) int dk_menu_split_stacked(void) { return 0; }"    # the test has its own
if weak not in body:
    raise SystemExit("split_stack: the menu's row is not asked where it was")
body = body.replace(weak, "")
set_camera = src[src.index("extern void sub_00153FE0_gen(void);"):]
set_camera = set_camera[:set_camera.index("\n}\n") + 3]
for hook, n in (("    split_stack_sync();\n", 2), ("split_stack_view(1);", 1), ("split_stack_view(0);", 1),
                ("split_stack_hook(va); if (stack) return stack;", 1), ("out->stacked = sp.n == 2 && split_stacked();", 1)):
    if src.count(hook) != n:
        raise SystemExit("split_stack: not joined up: " + hook.strip())
with tempfile.TemporaryDirectory(prefix="split_stack-") as d:
    d = pathlib.Path(d)
    (d / "stack.h").write_text(body + set_camera)
    exe = str(d / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(d), "-Iport",
                         "tests/split_stack/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=20)
    print((run.stdout + run.stderr).strip())
    if run.returncode or "all hold" not in run.stdout:
        raise SystemExit("split_stack: FAIL")
