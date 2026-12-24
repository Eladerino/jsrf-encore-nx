"""Compile REMOVE CUSTOM TRACK's pure sequence and its verified
backup, and run the dummy-data proof.

port/track_remove.h (the sequence) and port/track_remove_fs.h (the
exact-name check and the backup) are self-contained, so the test
builds test_remove.c alone against them. All fixtures are
synthetic trees in temp folders. Requires GCC on PATH. POSIX
hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("track_remove: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="track-remove-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/track_remove/test_remove.c",
               "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
