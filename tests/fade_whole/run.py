"""A piece of the HUD that fades does it as one picture (src/nv2a_dk/dk_hudkit.c,
hk_fade_plan): the strokes, the round joints, the outline and the shadow it is
drawn from never show through each other on the way.

Every test view the HUD has (dk_hud_test.h), the count, the words at the end,
the soul popup, the combo and the pages as they come and go among them, is
drawn by the plan in software and set beside the same piece drawn by itself on
a clear sheet and then faded once. The plain way, a vertex at a time, has to
fail the same test on GO!, or the test proves nothing.

Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="fade_whole-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-O2", "-Wall", "-Wextra", "-Isrc/nv2a_dk",
                         "tests/fade_whole/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    run = subprocess.run([exe] + sys.argv[1:], capture_output=True, text=True, timeout=300)
    print(run.stdout.strip())
    if run.returncode != 0:
        raise SystemExit(f"fade_whole: exit {run.returncode}\n{run.stderr}")
