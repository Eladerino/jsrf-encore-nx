"""Compile and drive the REAL kernel memory paths
(src/kernel/kernel_memory.c) and the real POSIX Win32 shim
(src/platform/win32_compat.c) over a 64 MB reservation standing in
for the guest view: review 3's real-kernel case for the page-taken
bitmap -- decommit / commit / protect agreement with the host's
actual page state, and the MEM_RELEASE-of-a-non-heap-start case
that must leave the bitmap untouched.

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("guest_bitmap: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]

with tempfile.TemporaryDirectory(prefix="guest_bitmap-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra",
               "-Isrc", "-Isrc/platform", "-Isrc/kernel",
               "tests/guest_bitmap/test_main.c",
               "src/kernel/kernel_memory.c",
               "src/platform/win32_compat.c",
               "src/platform/encore_env.c",   # jsrf_dbg_on (env overlay)
               "-o", exe, "-lpthread", "-lm"]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=60)
