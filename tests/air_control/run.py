"""AIR CONTROL (port/air_control.h and its hook in port/recomp_manual.c): the hook
as it is, over a made-up guest memory, with a stand-in for the game's own air
step (its turn, its brake and its fall). Checks how far a jump bends under
each choice, that the skater's table is put back, the dash once a jump and
back after a landing, a rail or a new jump, its speed and its fade, a wall
met on the way, and that a game of two, recorded runs, a boost at its target
and ORIGINAL stay the game's own; the burst's flames, blur and sound; and what
the press costs, does on landing and does with a pickup held. No game code or generated code is needed
(see tests/rcam_guest).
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
    print("air_control: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="air_control-") as d:
    gen = pathlib.Path(d) / "recomp" / "gen"
    gen.mkdir(parents=True)
    shutil.copy(root / "templates/runtime/recomp_types.h", gen)
    exe = f"{d}/test"
    inc = ["-I" + d] + ["-I" + p for p in (
        "port", "src", "src/nv2a_dk", "src/nv2a_gl", "src/kernel", "src/input",
        "src/platform", "src/audio", "templates/runtime")]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", *inc,
                         "tests/air_control/test_main.c", "tests/air_control/prefs.c", "-o", exe,
                         "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                   cwd=root, check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
    subprocess.run([exe], env=env, cwd=d, check=True, timeout=60)
