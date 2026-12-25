"""Compile the Win32 layer the Switch and Android builds run on, and drive its
handle registry and its multi-object wait.

Takes src/platform/win32_compat.c as it is (test_main.c). Built with
AddressSanitizer where GCC has it, so a closed handle that is followed into
freed memory fails the test instead of passing by luck. POSIX hosts only: the
Windows build uses the real Win32. Requires GCC on PATH; CC overrides it.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("w32_sync: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="w32-sync-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    base = cc + ["-std=gnu11", "-g", "-Wall", "-Isrc", "-Isrc/platform",
                 "tests/w32_sync/test_main.c", "src/platform/win32_compat.c",
                 "src/platform/encore_env.c",
                 "-o", exe, "-lm", "-lpthread"]
    asan = ["-fsanitize=address", "-fno-omit-frame-pointer"]
    if "-fsanitize" in " ".join(cc) or subprocess.run(
            base + asan, cwd=root, capture_output=True).returncode != 0:
        subprocess.run(base, cwd=root, check=True)
    env = dict(os.environ)
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
    run = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    if run.returncode != 0:
        raise SystemExit(f"w32_sync: exit {run.returncode}")
