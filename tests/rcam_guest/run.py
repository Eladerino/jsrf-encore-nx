"""The right-stick camera round the game's own camera: the hooks in
port/recomp_manual.c as they are, over a made-up guest memory, with a
stand-in for the follow camera's post step (the eye it keeps drawn a fifth of
the way each frame to 33 to 38 units from the skater on the line it was on,
and on a rail turned slowly behind them). Builds recomp_manual.c into the
test with the rest of the port left out: what the camera never calls is
unresolved, so no game code or generated code is needed.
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
    print("rcam_guest: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="rcam_guest-") as d:
    gen = pathlib.Path(d) / "recomp" / "gen"
    gen.mkdir(parents=True)
    shutil.copy(root / "templates/runtime/recomp_types.h", gen)
    exe = f"{d}/test"
    inc = ["-I" + d] + ["-I" + p for p in (
        "port", "src", "src/nv2a_dk", "src/nv2a_gl", "src/kernel", "src/input",
        "src/platform", "src/audio", "templates/runtime")]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", *inc,
                         "tests/rcam_guest/test_main.c", "tests/rcam_guest/prefs.c", "port/rcam_turn.c", "-o", exe,
                         "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                   cwd=root, check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
    subprocess.run([exe], env=env, cwd=d, check=True, timeout=60)
