"""Compile xbox_guest_span (src/kernel/xbox_memory_layout.h) into a test
of its edges: the first 64 KB, the RAM's end, spans that wrap round, and the
run's RAM size, and guest_text (port/recomp_manual.c, taken as it stands), the
bounded copy of a string the game points at (test_main.c). Requires GCC on PATH, including MinGW on
Windows. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

with tempfile.TemporaryDirectory(prefix="guest_span-") as directory:
    manual = (root / "port/recomp_manual.c").read_text(encoding="utf-8")
    (pathlib.Path(directory) / "guest_text.inc").write_text(
        manual.split("/* GUEST-TEXT-START", 1)[1].split("*/", 1)[1].split("/* GUEST-TEXT-END */", 1)[0], encoding="utf-8")
    exe = str(pathlib.Path(directory) / "guest_span.exe")
    subprocess.run(cc + ["-O2", "-std=gnu11", "-Wall", "-Wextra",
                         f"-I{directory}", "-Isrc", "-Isrc/platform", "-Isrc/kernel",
                         "tests/guest_span/test_main.c", "-o", exe], cwd=root, check=True)
    try:
        run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        sys.exit("guest_span: no end in 60 s")
text = run.stdout + run.stderr
print(text, end="")
if run.returncode != 0 or "guest_span: all cases pass" not in text:
    sys.exit(f"guest_span: exit {run.returncode}")
