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
banner, and every talk box, stays the game's, where nothing says what it holds.

Calls, speech bubbles and notices are played whole too, node by node as the
game walks them: for one of ours nothing of the game's shows at any frame, the
words are the page's as far as typed, and the caller's picture is read once.
One with a question, or a letter the Deck has not, is the game's throughout.

A mission's spoken call, a class of its own with the same words and portrait
under it, the same: ours from its first frame to its last, or the game's. The other counts and Jet Technique's score are taken
only as what they say they are.

A match's scores, a question, Retry and the message box: taken only with
everything about them known. The last three wait for an answer, so for them:
the game's is back at the very draw after the overlay can't draw, one that is
never drawn is given back within half a second and stays the game's, and the
answer shown is the game's own at that draw.

Now Loading and the pause page, each on a menu row (the pause's map is the game's
own draw, moved into ours and put back, with the game's signs left out): taken whole or not at all,
given back at the next draw when the overlay can't, never over a box of the
game's own, and gone with the picture after the game stops drawing them. The
pause's rows, their order and which can be picked are the game's own list; so
are the notebook's lines, with every English one of the game's kinds readable,
and the skaters' slots. A briefing says the mission's own kind, line, things and
way round, and is the game's when any of it can't be read or its area has no map.
The Garage's pages are the lists in its menu, with only what you have found where
the game's have only that, its words from the game's own tables, and up and down
become left and right only on the pages that the game has in a row.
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
        + cut("/* ---- Calls, speech bubbles and notices ----", "static void hud_hook_banner(void) {"))
weak = "__attribute__((weak)) int dk_menu_phone_hud_off(void) { return 0; }"    # the test has its own
if weak not in body:
    raise SystemExit("hud_catch: the phone's HUD row is not asked where it was")
body = body.replace(weak, "")
for row in ("loading", "pause", "brief", "garage"):                                                # and its own of these
    line = "__attribute__((weak)) int dk_menu_page_%s(void) { return 0; }" % row
    if line not in body:
        raise SystemExit("hud_catch: the page's row is not asked where it was")
    body = body.replace(line, "")
for real, here in (("0x001D0770u", "0x7000u"), ("MEM32(0x0019DCE0u)", "MEM32(0x7100u)"),
                   ("MEM32(MSG_TABLE + 4u)", "MEM32(0x7204u)"), ("hud_ptr_ok(MSG_TABLE + 4u, 4u)", "hud_ptr_ok(0x7204u, 4u)"),
                   ("hud_ptr_ok(BOOK_TEXTS + BOOK_ENGLISH, 4u)", "hud_ptr_ok(0x7304u, 4u)"), ("MEM32(BOOK_TEXTS + BOOK_ENGLISH)", "MEM32(0x7304u)"),
                   ("hud_ptr_ok(OBJECT_HOLDER, 4u) ? MEM32(OBJECT_HOLDER)", "hud_ptr_ok(0x7300u, 4u) ? MEM32(0x7300u)")):  # into the test's memory
    if body.count(real) != 1:
        raise SystemExit("hud_catch: " + real + " is not where it was")
    body = body.replace(real, here)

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
