"""Drive the music library's real lock (port/adx_lock.h) with host threads.

No game code: the threads, the guest lock and the pause are stand-ins. Covers
the count (nesting, a give from another thread, give all, a give with nothing
held), letting go round a wait, that the music thread goes first, that nobody
waits while holding the guest lock, and that a stuck holder costs five looks
and then the music rather than the game. Looks are 40 ms here, not a second.
POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("adx_lock: skipped, POSIX only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="adx_lock-") as directory:
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                    "-DADX_WAIT_MS=40", f"-I{root / 'port'}",
                    str(root / "tests/adx_lock/test_main.c"), "-o", exe], check=True)
    sys.exit(subprocess.run([exe], timeout=60).returncode)
