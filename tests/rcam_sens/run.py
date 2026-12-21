"""Compile the right-stick camera's shaping step and drive it without a console.

Takes the three response defines and rcam_shape from port/recomp_manual.c,
verbatim, and checks that the shipped defaults reproduce today's turn
bit for bit, that each invert flips only its own axis, and that the speed
scales the turn. Requires GCC on PATH.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text(encoding="utf-8")

defines = ""
for name in ("RCAM_DEAD", "RCAM_CURVE", "RCAM_YAW", "RCAM_PITCH"):
    m = re.search(r"^#define %s\b.*$" % name, src, re.M)
    if not m:
        print("FAIL: define %s not found in recomp_manual.c" % name)
        sys.exit(1)
    defines += m.group(0) + "\n"

start = src.index("/* ---- rcam stick shaping ---- */")
end = src.index("/* ---- end rcam stick shaping ---- */")
source = ("#include <math.h>\n#include <stdio.h>\n"
          + defines
          + src[start:end]
          + (root / "tests/rcam_sens/test_main.c").read_text(encoding="utf-8"))

with tempfile.TemporaryDirectory(prefix="rcam_sens-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-x", "c", "-", "-o", exe, "-lm"],
                   cwd=root, input=source, text=True, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    sys.exit(run.returncode)
