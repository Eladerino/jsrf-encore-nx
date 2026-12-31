#!/usr/bin/env python3
"""Drive the HUD catches of a race's words and of the mission's banner on
made-up guest memory: the functions themselves, cut out of port/recomp_manual.c, not copies.

Checked: a catch that leaves the game's draw out pops exactly what the game's
would have (a sign's method takes no argument, the countdown's takes one) and
touches nothing else; one that does not take it runs the game's, once; what
the overlay reads is what the node held, and is gone when the draws stop; and
Classic, a hidden HUD, a second player, another language, the phone's HUD row
off or a node that holds no such thing all keep the game's.

The banner is played whole, from an empty window to a closed one, a letter a
frame: the game's own never shows for one frame of a mission's line, wrapped,
longer than is read, ahead of the runner or left behind by it. Any other
banner, and every talk box, stays the game's.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text()
cc = shlex.split(os.environ.get("CC", "gcc"))


def cut(start, end):
    if src.count(start) != 1 or src.count(end) != 1:
        raise SystemExit("hud_catch: the catches are not where they were in port/recomp_manual.c")
    return src[src.index(start):src.index(end)]


body = (cut("/* ---- The countdown, and the words at the end ----",
            "/* ---- The pieces still to be redrawn, under the HUD log ----")
        + cut("static uint32_t s_talk_box_ms;", "/* Counts the lines the centre banner has been given")
        + cut("#define HUD_BANNER_TEXT_OFF", "static void hud_hook_banner(void) {"))
weak = "__attribute__((weak)) int dk_menu_phone_hud_off(void) { return 0; }"    # the test has its own
if weak not in body:
    raise SystemExit("hud_catch: the phone's HUD row is not asked where it was")
body = body.replace(weak, "")

with tempfile.TemporaryDirectory(prefix="hud_catch-") as d:
    d = pathlib.Path(d)
    (d / "catches.h").write_text(body)
    exe = str(d / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(d), "-Iport",
                         "tests/hud_catch/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=20)
    print((run.stdout + run.stderr).strip())
    if run.returncode or "all hold" not in run.stdout:
        raise SystemExit("hud_catch: FAIL")
