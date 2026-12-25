"""Compile the Android save-backup block (port/save_backup.h) and
drive it without the game.

Checks copy fidelity, the unchanged skip, the same-stamp collision
form, rotation across simulated launches -- with the setup screen's
<stamp>-setup folders in the same save-backups folder left alone --
and the failure path, against synthetic app folders. Requires GCC
on PATH. CC, when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
src = root / "tests/save_backup_android/test_main.c"

with tempfile.TemporaryDirectory(prefix="save_backup_android-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Werror",
                         "-Wno-error=format-truncation",
                         str(src), "-o", exe],
                   cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    sys.exit(run.returncode)
