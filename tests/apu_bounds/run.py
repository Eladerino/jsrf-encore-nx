"""Voice and HRTF numbers the sound processor does not have (Sheet row 1820).

Builds the real src/apu/apu_vp.c into tests/apu_bounds/test_main.c the way a
release does, with NDEBUG so its asserts are gone, under the address
sanitizer, and sends its front end the methods whose number indexes one of
its own arrays: each in range, which must act, and past the end, which must
be passed over and leave the arrays and the title's memory alone. Requires
GCC on PATH, on Linux. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("apu_bounds: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="apu_bounds-") as d:
    exe = f"{d}/test"
    subprocess.run(cc + ["-std=gnu11", "-O1", "-g", "-w", "-DNDEBUG", "-fsanitize=address,bounds",
                         "-fno-sanitize-recover=all", "-no-pie", "-Isrc/apu", "-Isrc", "-Isrc/kernel",
                         "-Isrc/platform", "-Iport", "tests/apu_bounds/test_main.c",
                         "src/platform/win32_compat.c", "src/platform/encore_env.c", "-o", exe,
                         "-lm", "-lpthread", "-Wl,--unresolved-symbols=ignore-all"], cwd=root, check=True)
    subprocess.run([exe], cwd=d, check=True, timeout=60)
