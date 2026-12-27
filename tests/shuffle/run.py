"""SHUFFLE: ENHANCED as cut down on Dec 27, 2026 (port/shuffle.h and its
hooks in port/recomp_manual.c): the hooks as they are, over a made-up
guest memory, with stand-ins for the game's own ground mover (its slide
entry, its bleed and its lean turn reading the rate out of guest data),
the landing picker, the combo end and the silent clears. Checks ORIGINAL
is the game's untouched, SPEED on what an entry wrote, STEERING on the
turn rate itself (scaled in the game's data for a sliding pass, restored
bit for bit after it, never standing on a pass with no slide), LEAN on
the lean's movement across a pass (rebuilt at the row's step from the
game's own step, which is only read, never swapped), a landing
and a boost left to the game, and that a game of two keeps the game's
shuffle. The auto-start, the combo hold, the refills and the boost
conversion are gone, and their absence is pinned below at the source as
well as by the scenarios. No game code or generated code is needed (see
tests/rcam_guest).
Requires GCC on PATH, on Linux. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import shutil
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("shuffle: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]

# The cut of Dec 27, 2026, pinned at the source: what was removed stays
# removed, and the steering mechanism is the rate swap, not a delta scale.
manual = (root / "port/recomp_manual.c").read_text()
header = (root / "port/shuffle.h").read_text()
for gone in ("ShuffleHold", "SHUFFLE_BAR_FULL", "SHUFFLE_FLASH_FRAMES",
             "shuffle_refill", "shuffle_boost_decel", "shuffle_steer_delta",
             "shuffle_stands_down", "shuffle_hold_stands", "shuffle_bar_step",
             "s_shuffle_pending", "s_shuffle_land_hold", "xbox_hud_read_shuffle_bar",
             "void sub_00099F10(void)", "void sub_0009C350(void)",
             "void sub_0009BB10(void)", "void sub_0009BB30(void)"):
    assert gone not in manual, f"shuffle: {gone} is back in recomp_manual.c"
    assert gone not in header, f"shuffle: {gone} is back in shuffle.h"
for f in ("src/nv2a_dk/dk_hudkit.c", "src/nv2a_dk/dk_hudkit.h",
          "src/nv2a_dk/nv2a_dk_menu_imgui.cpp"):
    assert "shuffle_bar" not in (root / f).read_text(), f"shuffle: the bar is back in {f}"
assert "shuffle_turn_rate" in header and "shuffle_turn_rate" in manual
assert "SHUFFLE_TURN_RATE_ADDR" in header
assert "shuffle_lean_moved" in header and "shuffle_lean_moved" in manual
assert "SHUFFLE_LEAN_STEP_ADDR" in header
# the charge step is the game's shared 0.1: the port reads it (the span
# check and the one read) and never writes it -- the swap idiom belongs
# to the private turn rate only
assert manual.count("SHUFFLE_LEAN_STEP_ADDR") == 2

cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="shuffle-") as d:
    gen = pathlib.Path(d) / "recomp" / "gen"
    gen.mkdir(parents=True)
    shutil.copy(root / "templates/runtime/recomp_types.h", gen)
    exe = f"{d}/test"
    inc = ["-I" + d] + ["-I" + p for p in (
        "port", "src", "src/nv2a_dk", "src/nv2a_gl", "src/kernel", "src/input",
        "src/platform", "src/audio", "templates/runtime")]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", *inc,
                         "tests/shuffle/test_main.c", "tests/shuffle/prefs.c", "-o", exe,
                         "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                   cwd=root, check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
    subprocess.run([exe], env=env, cwd=d, check=True, timeout=60)
