"""The mission's line for the Encore phone (port/phone_goal.h): the walk to it,
and no line at all when any step of it is not as expected.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="phone_goal-") as d:
    exe = str(pathlib.Path(d) / "test.exe")
    san = [] if os.name == "nt" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    subprocess.run(cc + ["-std=c11", "-O1", "-g", "-Wall", "-Wextra", *san, "-Iport", "tests/phone_goal/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    raise SystemExit(subprocess.run([exe], timeout=60).returncode)
