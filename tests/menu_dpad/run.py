"""Compile and drive the pure dpad-step machine in port/menu_dpad.h:
engage/hysteresis thresholds, the guest's repeat cadence, one-poll
pulses, per-axis independence, and the reset when the menu shuts.

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("menu dpad: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="menu-dpad-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/menu_dpad/test_main.c", "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
