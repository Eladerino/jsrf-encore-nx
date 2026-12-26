"""BOOST: HOLD (port/boost_hold.h and its hooks in port/recomp_manual.c): the
hooks as they are, over a made-up guest memory, with a stand-in for the
game's own item button and boost timer. Checks the rate against the game's
own (ten cans, 180 frames), a tap, letting go, running out, the game stopping
a boost, INFINITE SPRAY CANS, CANS FROM GRIND TRICKS, and that a game of two,
a recorded run, a held pickup and CLASSIC stay the game's own. No game code
or generated code is needed (see tests/rcam_guest).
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
    print("boost_hold: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="boost_hold-") as d:
    gen = pathlib.Path(d) / "recomp" / "gen"
    gen.mkdir(parents=True)
    shutil.copy(root / "templates/runtime/recomp_types.h", gen)
    exe = f"{d}/test"
    inc = ["-I" + d] + ["-I" + p for p in (
        "port", "src", "src/nv2a_dk", "src/nv2a_gl", "src/kernel", "src/input",
        "src/platform", "src/audio", "templates/runtime")]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", *inc,
                         "tests/boost_hold/test_main.c", "tests/boost_hold/prefs.c", "-o", exe,
                         "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                   cwd=root, check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
    subprocess.run([exe], env=env, cwd=d, check=True, timeout=60)
