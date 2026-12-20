"""Compile the draw distance (port/draw_distance.c, and its wrapper of the
zone picker in port/recomp_manual.c) and drive it without the game.

The pure half, test_main.c: port/draw_distance.c as it is. The setting's
names, the item fade each setting asks for (twice and three times the
game's reach, fading over the last tenth as the game's does), the step
that writes it over the game's floats and back bit for bit, and leaves
values it does not know alone, and the flight log's tallies of the bytes a
pick changed and of its callers.

The wrapper, hooks_main.c: the draw distance section of
port/recomp_manual.c, taken from the file as it is, with hooks_prelude.h
standing in for the engine and a stand-in for the game's pick. Every case
compares all of guest memory with the stand-in's picks alone: ORIGINAL
leaves it exactly so, NEARBY and FAR change the fade and nothing else,
going back to ORIGINAL restores it, a disc with other floats is never
written, the environment's setting at start, and the log run (which only
reads), whose lines are checked here.
Requires GCC on PATH, including MinGW on Windows.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Iport", "-Itests/draw_distance"]

manual = (root / "port/recomp_manual.c").read_text(encoding="utf-8")
start = manual.index("/* ---- Draw distance (port/draw_distance.c)")
end = manual.index("/* ---- The HUD styles: NTSC interface")
first_line = manual.count("\n", 0, start) + 1
hooks_tu = ('#include "hooks_prelude.h"\n'
            f'#line {first_line} "port/recomp_manual.c"\n'
            + manual[start:end]
            + '#line 1 "tests/draw_distance/hooks_main.c"\n'
            + (root / "tests/draw_distance/hooks_main.c").read_text(encoding="utf-8"))

# mode: (environment, lines the log must hold, lines it must not)
modes = {
    "quiet": ({}, [
        "[DRAWDIST] draw distance ORIGINAL (JSRF_DRAW_DISTANCE unset)",
        "[DRAWDIST] draw distance NEARBY (from the menu)",
        "item fade NEARBY: from 900 to 1000",
        "item fade FAR: from 1350 to 1500",
        "item fade ORIGINAL: from 450 to 500",
        "the item fade at 001CA6B8 reads 3CA3D70A 43E10000 43FA8000, not the game's",
    ], ["picks over", "scenery object after a pick"]),
    "env": ({"JSRF_DRAW_DISTANCE": "2"}, [
        "[DRAWDIST] draw distance FAR (JSRF_DRAW_DISTANCE =2)",
        "item fade FAR: from 1350 to 1500",
    ], ["picks over"]),
    "log": ({"JSRF_DRAWDIST_LOG": "1"}, [
        "stage 12, the scenery object after a pick: 00000000 00000000 00000000 00000000 | "
        "00000001 ",
        "stage 13, the scenery object after a pick:",
        "stage 13 ORIGINAL (zones to add 0, not yet in): 300 picks over 300 frames, "
        "300 changed the object; bytes changed most (+offset x picks): +10 x300 +40 x7; "
        "callers: 0007C020 x75 0006B010 x226; picks for another object: 1; item fade ORIGINAL",
    ], ["item fade NEARBY"]),
}

failed = False
with tempfile.TemporaryDirectory(prefix="draw_distance-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    hooks = str(pathlib.Path(directory) / "hooks.exe")
    hooks_src = pathlib.Path(directory) / "hooks_tu.c"
    hooks_src.write_text(hooks_tu, encoding="utf-8")
    subprocess.run(cc + flags + ["port/draw_distance.c", "tests/draw_distance/test_main.c",
                                 "-o", exe, "-lm"], cwd=root, check=True)
    subprocess.run(cc + flags + ["port/draw_distance.c", str(hooks_src), "-o", hooks, "-lm"],
                   cwd=root, check=True)

    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    failed |= run.returncode != 0

    for mode, (env, want, never) in modes.items():
        e = {k: v for k, v in os.environ.items()
             if k not in ("JSRF_DRAW_DISTANCE", "JSRF_DRAWDIST_LOG")}
        e.update(env)
        run = subprocess.run([hooks, mode], capture_output=True, text=True, timeout=60, env=e)
        print(f"-- the wrapper, {mode} --")
        print(run.stdout, end="")
        bad = run.returncode != 0
        for line in want:
            if line not in run.stderr:
                print(f"FAIL: no '{line}' in the log")
                bad = True
        for line in never:
            if line in run.stderr:
                print(f"FAIL: '{line}' in the log")
                bad = True
        if bad:
            print(run.stderr, end="")
        failed |= bad

print("draw_distance:", "FAILED" if failed else "all passed")
sys.exit(1 if failed else 0)
