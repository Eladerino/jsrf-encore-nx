"""MUSIC, EFFECTS and VOICE VOLUME (port/volume_mixer.h and the hooks in
port/recomp_manual.c): the hooks as they are, over a made-up guest memory, with
stand-ins for the game's sound device and stream manager. Checks that at 100
every volume the game sets goes through untouched, which level each stream and
each bank's sounds are on, how far a level lowers them, that nothing ever goes
up, that the saved levels hold from the first sound of a run, and that a sound
that loops follows a level as it moves. No game code, sounds or generated code
are needed.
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
    print("volume_mixer: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="volume_mixer-") as d:
    gen = pathlib.Path(d) / "recomp" / "gen"
    gen.mkdir(parents=True)
    shutil.copy(root / "templates/runtime/recomp_types.h", gen)
    exe = f"{d}/test"
    inc = ["-I" + d] + ["-I" + p for p in (
        "port", "src", "src/nv2a_dk", "src/nv2a_gl", "src/kernel", "src/input",
        "src/platform", "src/audio", "templates/runtime")]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", *inc,
                         "tests/volume_mixer/test_main.c", "tests/volume_mixer/prefs.c", "-o", exe,
                         "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                   cwd=root, check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
    for case in ("stock", "saved", "live"):
        run = subprocess.run([exe, case], env=env, cwd=d, timeout=60, text=True, capture_output=True)
        print(run.stdout.strip())
        if run.returncode:
            raise SystemExit(f"{case}: exit {run.returncode}\n{run.stderr}")
        named = run.stderr.count("[MIX]")
        want = {"stock": 0, "saved": 4, "live": 0}[case]
        if named != want:
            raise SystemExit(f"{case}: {named} sounds named in the log, not {want}\n{run.stderr}")
