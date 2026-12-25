"""Compile the real kernel file/mods/path layers and drive W2's two
seams: the pure watch/leg state machines in port/npw_watch.h, and the
leg's publish path through the real xbox_now_playing_notify_id.

Only logging, the symbolic-link table and the banner publish are
stubbed (test_main.c). Requires GCC on PATH. POSIX hosts only.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("npw watch: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="npw-watch-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Iport", "-Isrc",
               "-Isrc/platform",
               "tests/npw_watch/test_main.c",
               "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
               "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
               "-o", exe, "-lm", "-lpthread"]
    subprocess.run(command, cwd=root, check=True)
    tree = work / "tree"
    tree.mkdir()
    env = dict(os.environ, NPW_TEST_ROOT=str(tree))
    subprocess.run([exe], check=True, timeout=30, env=env)
