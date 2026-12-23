"""Compile and drive the achievements guest wiring (port/ach_probe.c
+ port/ach_runtime.c, included the way recomp_manual.c includes them)
over a fake guest space whose player pages are unmapped mid-test:
the row 1014 lifetime checks. Also pins the wiring at the source:
stage_note in recomp_manual.c must call ach_player_invalidate().

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("ach_tick: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]

manual = (root / "port/recomp_manual.c").read_text()
start = manual.index("static void stage_note")
end = manual.index("void xbox_file_open_hook")
assert "ach_player_invalidate();" in manual[start:end], \
    "stage_note does not invalidate the player pointer on a stage load"

with tempfile.TemporaryDirectory(prefix="ach_tick-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/ach_tick/test_main.c", "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
