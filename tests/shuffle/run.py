"""SHUFFLE: ENHANCED (port/shuffle.h and its hooks in port/recomp_manual.c):
the hooks as they are, over a made-up guest memory, with stand-ins for the
game's own ground mover (its slide entry, its bleed and its lean), the
landing picker, the combo end and the silent clears. Checks ORIGINAL is
the game's untouched, the two rows on an entry and on the lean, the
auto-start on a landing press and the combo it keeps, the bar's drain,
its banking by the game's own call and by the fallback, the trick
buttons' refills once a type, a boost fed into the slide, and that a
game of two keeps the game's shuffle. No game code or generated code is
needed (see tests/rcam_guest).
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
